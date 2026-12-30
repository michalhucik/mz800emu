/**
 * @file wd279x.c
 * @brief Nová implementace WD279x - vrstva chip (true-bus), fáze B.
 *
 * Implementuje:
 *  - Type I příkazy (RESTORE, SEEK, STEP, STEP-IN, STEP-OUT)
 *  - Type II příkazy (READ SECTOR, WRITE SECTOR)
 *  - Type III: READ ADDRESS (READ TRACK, WRITE TRACK = stub NOT_READY)
 *  - Type IV: FORCE INTERRUPT (0xD0 terminace, 0xD8 sticky INTRQ)
 *  - Status registr s command-type specific sémantikou (Type I vs II/III)
 *  - Live bity v Type I: TRACK0 (S2) podle regTRACK==0, INDEX (S1) osciluje
 *  - Multiblock R/W (přechod na další sektor po posledním bajtu)
 *  - 5x čtení STATUS bez DATA = simulovaný konec sektoru ("BASIC verify")
 *
 * ## Port-offset mapping
 *
 * | offset | port  | název    | význam                                  |
 * |--------|-------|----------|-----------------------------------------|
 * |   0    | 0xD8h | CMDSTS   | R: Status, W: Command                   |
 * |   1    | 0xD9h | TRACK    | Track registr                           |
 * |   2    | 0xDAh | SECTOR   | Sector registr                          |
 * |   3    | 0xDBh | DATA     | Data registr                            |
 * |   4    | 0xDCh | MOTOR    | Motor / drive select                    |
 * |   5    | 0xDDh | SIDE     | Side select                             |
 * |   6    | 0xDEh | DENSITY  | Density select                          |
 * |   7    | 0xDFh | EINT     | HD Patch INT enable (Sharp specific)    |
 *
 * ## Timing
 *
 * Fáze B: všechny příkazy proběhnou OKAMŽITĚ. BUSY bit se nikdy nedrží
 * mezi dvěma čteními status registru - tj. ROM uvidí BUSY=0 ihned po
 * zápisu příkazu. To je v rozporu s reálným HW, ale pro funkční smoke
 * test (boot CP/M z DSK) postačí. Reálný timing přichází ve fázi C.
 *
 * License: GPLv3.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "wd279x.h"
#include "wd279x_internal.h"
#include "fdc.h"
#include "libs/dsk/dsk.h"
#include "libs/dsk/dsk_tools.h"
#include "media_writes.h"

/* Konstanty WDST_*, FDCPORT_* a deklarace helperů (current_drive,
 * drive_is_ready, compute_abstrack, set_track_position) jsou sdílené přes
 * wd279x_internal.h - umožňuje split do wd279x_write_track.c
 * a wd279x_read_track.c. */

/* ====================================================================
 * Pomocné funkce - drive / DSK přístup
 * ==================================================================== */

/**
 * @brief Vrátí aktuálně vybranou mechaniku (z MOTOR registru).
 *
 * @param chip ukazatel na chip.
 * @return ukazatel na st_FDDrive nebo NULL pokud chip nemá drives
 *         napojené.
 */
struct st_FDDrive *current_drive(st_WD279X *chip)
{
    if (!chip->drives)
        return NULL;
    const int drv_id = chip->wd1773 ? sfd800_drive(&chip->sfd800) : chip->MOTOR & 0x03;
    if (drv_id < 0) return NULL;
    return &chip->drives[drv_id];
}

/**
 * @brief Test zda je aktuálně vybraná mechanika ready (mounted s DSK).
 *
 * Ready = mechanika má namountovaný DSK obraz s platnou geometrií.
 * Pozn.: motor stav (bit 7 MOTOR) zatím neuvažujeme - reálný WD279x
 * vyžaduje běžící motor pro ready=1, ale Sharp ROM motor zapíná těsně
 * před operacemi a očekává okamžitou reakci. Fáze C upraví na timing-
 * aware ready (spin-up delay).
 *
 * @param chip ukazatel na chip.
 * @return 1 = ready, 0 = not ready.
 */
int drive_is_ready(st_WD279X *chip)
{
    if (chip->wd1773 && !sfd800_motor(&chip->sfd800)) return 0;
    struct st_FDDrive *drv = current_drive(chip);
    if (!drv)
        return 0;
    return (drv->mounted && drv->handler_valid && drv->geometry_valid) ? 1 : 0;
}

/**
 * @brief Vypočítá absolutní stopu pro abstrack v Extended DSK formátu.
 *
 * Pořadí: side-interleaved per track - abstrack = track * sides + side.
 * Pro single-sided disketu je side vždy 0 a sides=1, takže abstrack=track.
 *
 * @param drv mechanika (musí mít geometry_valid=1).
 * @param track logická stopa (0..tracks-1).
 * @param side strana (0 nebo 1).
 * @return absolutní stopa (0..total_tracks-1), nebo 0xFF pokud
 *         přesahuje rozsah.
 */
uint8_t compute_abstrack(struct st_FDDrive *drv, uint8_t track, uint8_t side)
{
    if (!drv || !drv->geometry_valid)
        return 0xFF;

    uint8_t sides = drv->geometry.sides ? drv->geometry.sides : 1;
    if (side >= sides)
        return 0xFF;
    if (track >= drv->geometry.tracks)
        return 0xFF;

    return (uint8_t)((track * sides) + side);
}

/**
 * @brief Synchronizuje "drive head position" (positioned_track/side) s chip
 *        registry (regTRACK/SIDE). Reset positioned_sector a next_id_pos,
 *        pokud u track/side došlo ke změně. Volá se před Type II/III commandy.
 *
 * Symetrie s _old_ wd279x_old_set_track() ř. 470: porovnává drive.TRACK
 * s regTRACK a drive.SIDE s FDC->SIDE; pokud se liší, reset drive.SECTOR=0
 * a update cache. Bez tohoto by READ ADDRESS po změně strany pokračoval
 * od polohy na předchozí straně.
 *
 * @return 1 pokud track existuje (= compute_abstrack OK), 0 jinak.
 */
int set_track_position(st_WD279X *chip, struct st_FDDrive *drv)
{
    uint8_t side = chip->SIDE & 0x01;
    if (chip->positioned_track != chip->regTRACK
        || chip->positioned_side != side)
    {
        chip->positioned_sector = 0;
        chip->next_id_pos = 0;
        chip->positioned_track = chip->regTRACK;
        chip->positioned_side = side;
    }
    return (compute_abstrack(drv, chip->regTRACK, side) != 0xFF) ? 1 : 0;
}

/* ====================================================================
 * Status build - sestavení regSTATUS pro Type I s live bity
 * ==================================================================== */

/**
 * @brief Vrátí status registr v sémantice příkazů typu I.
 *
 * Základ je regSTATUS (TRACK0 z posledního příkazu typu I, po Force
 * Interrupt 0). Podle mechaniky se při každém čtení doplní S7 NOT READY
 * (žádný obraz) a S6 WRITE PROTECT (vložená disketa jen pro čtení; prázdná
 * mechanika hlásí S6 = 0, stejně tak status po přerušeném příkazu typu
 * II/III, viz do_force_interrupt()). Bit S1 INDEX se nenastavuje.
 *
 * Nemá vedlejší efekty.
 *
 * @param chip ukazatel na chip.
 * @return složený status registr v Type I sémantice.
 */
static uint8_t build_type1_status(st_WD279X *chip)
{
    uint8_t status = chip->regSTATUS;

    /* Symetrie s _old_: TRACK0 a INDEX nejsou "live" počítané v každém
     * status read - jsou sticky v regSTATUS, nastavované pouze v do_type1()
     * po úspěšném dokončení Type I příkazu. Po Force Interrupt _old_
     * resetuje regSTATUS = 0 a vrací clean status, NIKOLIV recomputovaný
     * TRACK0 z aktuální polohy hlavy. Sharp ROM tohle clean status očekává.
     *
     * Dynamické jsou NOT_READY (připravenost mechaniky) a WRITE PROTECT
     * (ochrana vložené diskety): zjišťují se při každém čtení a přepisují
     * hodnotu v regSTATUS. Podle datasheetu S6 ve stavu typu I kopíruje
     * vstup WPRT#.
     *
     * Reference: wd279x_old.c ř. 1594 (default case: `*io_data = ~regSTATUS`
     * bez live computation), ř. 561 (TRACK0 set pouze v do_command po Type I). */
    status &= (uint8_t)~(WDST_NOT_READY | WDST_T1_WP);

    if (!drive_is_ready(chip))
    {
        /* Drive není ready (žádný DSK obraz). */
        status |= WDST_NOT_READY;
    }
    else if (current_drive(chip)->readonly && !chip->wp_masked)
    {
        status |= WDST_T1_WP;
    }

    return status;
}

/* ====================================================================
 * Type I příkazy (Restore, Seek, Step, Step-In, Step-Out)
 * ==================================================================== */

/**
 * @brief Provede Type I příkaz.
 *
 * Změna regTRACK probíhá podle příkazu (RESTORE = 0, SEEK = regDATA,
 * STEP/STEP-IN/STEP-OUT = ±1 podle direction_latch resp. směru).
 * Bit U (update Track, bit 4 příkazu) určuje, zda STEP modifikuje
 * regTRACK; pokud U=0, regTRACK zůstává nezměněn (ale pohyb hlavy se
 * provede - fáze C bude rozlišovat).
 *
 * Status mode po dokončení: Type I, BUSY=0, INTRQ aktivní (sticky).
 *
 * @param chip ukazatel na chip.
 * @param command true-bus hodnota příkazu (0x00..0x7F).
 */
static void do_type1(st_WD279X *chip, uint8_t command)
{
    uint8_t high = (uint8_t)(command >> 4);
    chip->status_mode = WD279X_STATUS_MODE_TYPE_I;
    chip->data_counter = 0;
    chip->buffer_pos = 0;

    if (!drive_is_ready(chip))
    {
        chip->regSTATUS = WDST_NOT_READY;
        chip->intrq_active = 1;
        return;
    }

    /* Reset status, postupně doplníme bity. */
    chip->regSTATUS = 0;

    if (high == 0x00)
    {
        /* RESTORE: hlava na track 0. */
        chip->regTRACK = 0;
        chip->direction_latch = -1;
    }
    else if (high == 0x01)
    {
        /* SEEK: track <- data. */
        if (chip->regDATA > chip->regTRACK)
            chip->direction_latch = +1;
        else if (chip->regDATA < chip->regTRACK)
            chip->direction_latch = -1;
        chip->regTRACK = chip->regDATA;
    }
    else if ((command & 0xE0) == 0x20)
    {
        /* STEP (0x20-0x3F): ve směru direction_latch. */
        uint8_t update = (command & 0x10) ? 1 : 0;
        if (update)
        {
            if (chip->direction_latch >= 0)
            {
                /* Krok dovnitř (+1). */
                if (chip->regTRACK < 0xFF)
                    chip->regTRACK++;
            }
            else
            {
                /* Krok ven (-1). */
                if (chip->regTRACK > 0)
                    chip->regTRACK--;
            }
        }
    }
    else if ((command & 0xE0) == 0x40)
    {
        /* STEP-IN (0x40-0x5F): track +1, direction = +1. */
        chip->direction_latch = +1;
        uint8_t update = (command & 0x10) ? 1 : 0;
        if (update && chip->regTRACK < 0xFF)
            chip->regTRACK++;
    }
    else if ((command & 0xE0) == 0x60)
    {
        /* STEP-OUT (0x60-0x7F): track -1, direction = -1. */
        chip->direction_latch = -1;
        uint8_t update = (command & 0x10) ? 1 : 0;
        if (update && chip->regTRACK > 0)
            chip->regTRACK--;
    }

    /* Pozn.: positioned_sector reset NEděláme zde - dělá to
     * set_track_position() called před Type II/III. To matchuje _old_
     * set_track() ř. 470 který je volaný v Type II/III command path,
     * NE v Type I path. */

    /* Po Type I: BUSY=0, INTRQ aktivní (sticky).
     *
     * HEAD_LOAD bit (S5) NEsetujeme - reálný chip ho propaguje z HLD pin
     * a v Type I status je odraz HLT (head load timing) signálu, který
     * je timing-řízený. _old_ implementace tento bit také neaktivuje
     * (jen TRACK0 pokud regTRACK==0). Sharp ROM po Type I příkazu testuje
     * konkrétní bity statusu a HEAD_LOAD=1 ji vyhodí z očekávaného stavu
     * - viz iorqlog porovnání OLD (status 0xFB = ~0x04) vs NEW
     * (dříve 0xDB = ~0x24). */
    chip->intrq_active = 1;

    /* TRACK0 sticky bit - nastavíme do regSTATUS pokud hlava skončila
     * na stopě 0. Symetrie s _old_ ř. 560-562. Force Interrupt regSTATUS
     * resetuje na 0, takže TRACK0 nepřežije přerušení (záměr - Sharp
     * ROM po FI očekává clean status). */
    if (chip->regTRACK == 0)
    {
        chip->regSTATUS |= WDST_T1_TRACK0;
    }

    /* One-shot BUSY pro první čtení STATUS po Type I. Sharp ROM po
     * vyslání RESTORE/SEEK/STEP očekává sekvenci "first read BUSY=1,
     * next reads BUSY=0 + result" - signál že příkaz reálně proběhl.
     * Bez tohoto se ROM zacyklí (čeká BUSY→0 přechod který nikdy
     * nepřijde). Symetrie s _old_ STATUS_SCRIPT case 1
     * (wd279x_old.c ř. 563 + ř. 1559). */
    chip->pending_busy_status = 1;
}

/* ====================================================================
 * Type II R/W sektor
 * ==================================================================== */

/**
 * @brief Najde geometrii a načte sektor do bufferu (pro READ SECTOR).
 *
 * Použije libs/dsk: získá per-sector velikost přes
 * dsk_read_short_sector_info() a načte sektor přes dsk_rw_sector().
 *
 * @param chip ukazatel na chip.
 * @param drv mechanika (musí být ready).
 * @return 1 = OK (buffer obsahuje data, current_sector_size nastaveno),
 *         0 = chyba (RNF nebo I/O error).
 */
static int load_sector_into_buffer(st_WD279X *chip, struct st_FDDrive *drv)
{
    uint8_t side = chip->SIDE & 0x01;
    uint8_t abstrack = compute_abstrack(drv, chip->regTRACK, side);
    if (abstrack == 0xFF)
    {
#ifdef FDC_DIAG
        fprintf(stderr, "fdc: RNF compute_abstrack(track=%u, side=%u) failed "
                        "(geometry: tracks=%u sides=%u total=%u)\n",
                chip->regTRACK, side,
                drv->geometry.tracks, drv->geometry.sides,
                drv->geometry.total_tracks);
#endif
        return 0;
    }

    /* Zjisti velikost sektoru - bez ní nevíme kolik bajtů číst. */
    uint32_t sec_offset = 0;
    uint16_t ssize_bytes = 0;
    if (EXIT_SUCCESS != dsk_read_short_sector_info(&drv->handler, NULL, NULL,
                                                    abstrack, chip->regSECTOR,
                                                    &sec_offset, &ssize_bytes))
    {
#ifdef FDC_DIAG
        fprintf(stderr, "fdc: RNF dsk_read_short_sector_info(abstrack=%u "
                        "track=%u side=%u sector=0x%02X) failed\n",
                abstrack, chip->regTRACK, side, chip->regSECTOR);
#endif
        return 0;
    }
    if (ssize_bytes == 0 || ssize_bytes > WD279X_BUFFER_SIZE)
    {
#ifdef FDC_DIAG
        fprintf(stderr, "fdc: RNF bad ssize=%u (max %u) abstrack=%u sector=0x%02X\n",
                ssize_bytes, WD279X_BUFFER_SIZE, abstrack, chip->regSECTOR);
#endif
        return 0;
    }

    if (EXIT_SUCCESS != dsk_rw_sector(&drv->handler, DSK_RWOP_READ, NULL, NULL,
                                       abstrack, chip->regSECTOR, chip->buffer))
    {
#ifdef FDC_DIAG
        fprintf(stderr, "fdc: dsk_rw_sector(READ abstrack=%u sector=0x%02X) failed\n",
                abstrack, chip->regSECTOR);
#endif
        return 0;
    }

    chip->current_sector_size = ssize_bytes;
    chip->data_counter = ssize_bytes;
    chip->buffer_pos = 0;

    /* Pozice hlavy = sektor co jsme právě načetli. Symetrie s _old_
     * seek_to_sector ř. 234 (`drive.SECTOR = sector`). */
    chip->positioned_sector = chip->regSECTOR;
    chip->next_id_pos = 0;

#ifdef FDC_DIAG
    /* DIAG trace: loaded sector content (first 8 bytes for identification). */
    fprintf(stderr, "fdc: LOADED abstrack=%u track=%u side=%u sector=0x%02X size=%u "
                    "buffer[0..7]=%02X %02X %02X %02X %02X %02X %02X %02X\n",
            abstrack, chip->regTRACK, side, chip->regSECTOR, ssize_bytes,
            chip->buffer[0], chip->buffer[1], chip->buffer[2], chip->buffer[3],
            chip->buffer[4], chip->buffer[5], chip->buffer[6], chip->buffer[7]);
#endif
    return 1;
}

/**
 * @brief Zapíše obsah bufferu jako sektor do DSK obrazu.
 *
 * Volá se po obdržení posledního bajtu sektoru ve WRITE SECTOR.
 *
 * @param chip ukazatel na chip.
 * @param drv mechanika.
 * @return 1 = OK, 0 = chyba (RNF, WP nebo I/O).
 */
static int flush_buffer_to_sector(st_WD279X *chip, struct st_FDDrive *drv)
{
    if (drv->readonly)
    {
#ifdef FDC_DIAG
        fprintf(stderr, "fdc: WRITE rejected - drive R/O (track=%u side=%u sector=0x%02X)\n",
                chip->regTRACK, chip->SIDE & 0x01, chip->regSECTOR);
#endif
        return 0;
    }

    uint8_t side = chip->SIDE & 0x01;
    uint8_t abstrack = compute_abstrack(drv, chip->regTRACK, side);
    if (abstrack == 0xFF)
    {
#ifdef FDC_DIAG
        fprintf(stderr, "fdc: WRITE compute_abstrack failed (track=%u side=%u sector=0x%02X)\n",
                chip->regTRACK, side, chip->regSECTOR);
#endif
        return 0;
    }

    if (EXIT_SUCCESS != dsk_rw_sector(&drv->handler, DSK_RWOP_WRITE, NULL, NULL,
                                       abstrack, chip->regSECTOR, chip->buffer))
    {
#ifdef FDC_DIAG
        fprintf(stderr, "fdc: dsk_rw_sector(WRITE abstrack=%u sector=0x%02X) failed\n",
                abstrack, chip->regSECTOR);
#endif
        return 0;
    }
    /* Zápis na médium (checkpoint záznamu vstupů, media_writes.h). */
    MEDIA_WRITES_NOTE();
#ifdef FDC_DIAG
    fprintf(stderr, "fdc: FLUSHED abstrack=%u track=%u side=%u sector=0x%02X "
                    "buffer[0..7]=%02X %02X %02X %02X %02X %02X %02X %02X\n",
            abstrack, chip->regTRACK, side, chip->regSECTOR,
            chip->buffer[0], chip->buffer[1], chip->buffer[2], chip->buffer[3],
            chip->buffer[4], chip->buffer[5], chip->buffer[6], chip->buffer[7]);
#endif
    return 1;
}

/**
 * @brief Provede Type II příkaz (READ SECTOR / WRITE SECTOR).
 *
 * @param chip ukazatel na chip.
 * @param command true-bus hodnota příkazu (0x80..0xBF).
 */
static void do_type2(st_WD279X *chip, uint8_t command)
{
    chip->status_mode = WD279X_STATUS_MODE_TYPE_II_III;
    chip->multiblock_rw = (command & 0x10) ? 1 : 0;
    chip->data_counter = 0;
    chip->buffer_pos = 0;
    chip->regSTATUS = 0;

    struct st_FDDrive *drv = current_drive(chip);
    if (!drive_is_ready(chip))
    {
        chip->regSTATUS = WDST_NOT_READY;
        chip->intrq_active = 1;
        return;
    }

    /* set_track_position: sync drive head position s regTRACK/SIDE
     * (= _old_ set_track). Reset positioned_sector pokud došlo k track/side
     * změně. Volá se před Type II/III commandy. */
    if (!set_track_position(chip, drv))
    {
        chip->regSTATUS = WDST_T2_RNF;
        chip->intrq_active = 1;
        return;
    }

    if ((command & 0xE0) == 0x80)
    {
        /* READ SECTOR: načti sektor do bufferu, nastav DRQ + BUSY. */
        if (!load_sector_into_buffer(chip, drv))
        {
            chip->regSTATUS = WDST_T2_RNF;
            chip->intrq_active = 1;
            return;
        }
        chip->regSTATUS = WDST_BUSY | WDST_T2_DRQ;
    }
    else /* 0xA0..0xBF = WRITE SECTOR */
    {
        if (drv->readonly)
        {
            chip->regSTATUS = WDST_T2_WP;
            chip->intrq_active = 1;
            return;
        }

        /* Pro WRITE potřebujeme znát velikost sektoru, abychom věděli
         * kdy je buffer plný. Zjisti přes sector info. */
        uint8_t abstrack = compute_abstrack(drv, chip->regTRACK, chip->SIDE & 0x01);
        uint32_t sec_offset = 0;
        uint16_t ssize_bytes = 0;
        if (abstrack == 0xFF
            || EXIT_SUCCESS != dsk_read_short_sector_info(&drv->handler, NULL, NULL,
                                                          abstrack, chip->regSECTOR,
                                                          &sec_offset, &ssize_bytes)
            || ssize_bytes == 0
            || ssize_bytes > WD279X_BUFFER_SIZE)
        {
            chip->regSTATUS = WDST_T2_RNF;
            chip->intrq_active = 1;
            return;
        }
        chip->current_sector_size = ssize_bytes;
        chip->data_counter = ssize_bytes;
        chip->buffer_pos = 0;
        chip->regSTATUS = WDST_BUSY | WDST_T2_DRQ;
    }
}

/* ====================================================================
 * Type III - READ ADDRESS, READ TRACK, WRITE TRACK
 * ==================================================================== */

/**
 * @brief Index ID pole, které jako další projede pod hlavou.
 *
 * Pořadí na stopě = pořadí Sector Info v hlavičce stopy DSK. Po změně stopy
 * nebo strany začíná prvním ID polem, po READ SECTOR polem za přečteným
 * sektorem, po READ ADDRESS polem za tím, které příkaz vrátil. Za posledním
 * polem pokračuje prvním.
 *
 * @param chip ukazatel na chip (po set_track_position()).
 * @param info hlavička stopy, `info->sectors` v rozsahu 1..DSK_MAX_SECTORS.
 * @return index do `info->sinfo`.
 */
static uint8_t next_id_field_index(const st_WD279X *chip, const st_DSK_TRACK_HEADER_INFO *info)
{
    if (chip->next_id_pos != 0)
    {
        return (uint8_t)((chip->next_id_pos - 1) % info->sectors);
    }
    if (chip->positioned_sector != 0)
    {
        for (uint8_t i = 0; i < info->sectors; i++)
        {
            if (info->sinfo[i].sector == chip->positioned_sector)
            {
                return (uint8_t)((i + 1) % info->sectors);
            }
        }
    }
    return 0;
}

/**
 * @brief Provede READ ADDRESS (0xC0..0xCF).
 *
 * Vrátí 6 bajtů nejbližšího ID pole v pořadí podle datasheetu WD279x: stopa,
 * strana, číslo sektoru, kód délky N (0 = 128, 1 = 256, 2 = 512, 3 = 1024 B),
 * CRC1, CRC2. První čtyři bajty jsou ID pole uložené v obrazu DSK. Číslo
 * stopy z ID pole se zapíše do regSECTOR (datasheet).
 *
 * Opakovaný příkaz na téže stopě vrací postupně ID pole dalších sektorů, viz
 * next_id_field_index(). Otáčení v čase se nemodeluje: mezi dvěma příkazy
 * hlava vždy mine právě jedno ID pole, ať trvá prodleva jakkoli dlouho.
 *
 * Odchylky: CRC1 a CRC2 jsou vždy 0, hustota (port 0DEh) se nekontroluje.
 *
 * Chyby: prázdná mechanika = NOT READY; stopa v obrazu není nebo nemá žádný
 * sektor = RNF. V obou případech se nepřenáší žádný bajt.
 *
 * @param chip ukazatel na chip.
 */
static void do_read_address(st_WD279X *chip)
{
    chip->status_mode = WD279X_STATUS_MODE_TYPE_II_III;
    chip->data_counter = 0;
    chip->buffer_pos = 0;
    chip->regSTATUS = 0;

    struct st_FDDrive *drv = current_drive(chip);
    if (!drive_is_ready(chip))
    {
        chip->regSTATUS = WDST_NOT_READY;
        chip->intrq_active = 1;
        return;
    }

    /* Poloha hlavy podle regTRACK a SIDE; po změně začíná stopa od začátku. */
    if (!set_track_position(chip, drv))
    {
        chip->regSTATUS = WDST_T2_RNF;
        chip->intrq_active = 1;
        return;
    }

    uint8_t abstrack = compute_abstrack(drv, chip->regTRACK, chip->SIDE & 0x01);
    st_DSK_TRACK_HEADER_INFO info;
    if (EXIT_SUCCESS != dsk_tools_read_track_header_info(&drv->handler, abstrack, &info)
        || info.sectors == 0 || info.sectors > DSK_MAX_SECTORS)
    {
        chip->regSTATUS = WDST_T2_RNF;
        chip->intrq_active = 1;
        return;
    }

    uint8_t idx = next_id_field_index(chip, &info);
    const st_DSK_SECTOR_INFO *id = &info.sinfo[idx];

    chip->buffer[0] = id->track;
    chip->buffer[1] = id->side;
    chip->buffer[2] = id->sector;
    /* Nevyplněný kód u sektoru: platí společný kód stopy (stejně jako libs/dsk). */
    chip->buffer[3] = (id->ssize != 0) ? id->ssize : info.ssize;
    chip->buffer[4] = 0x00; /* CRC1 - nepočítá se */
    chip->buffer[5] = 0x00; /* CRC2 - nepočítá se */

    chip->regSECTOR = id->track;
    chip->positioned_sector = id->sector;
    chip->next_id_pos = (uint8_t)((idx + 1) % info.sectors + 1);

    chip->data_counter = 6;
    chip->current_sector_size = 6;
    chip->buffer_pos = 0;

    chip->regSTATUS = WDST_BUSY | WDST_T2_DRQ;
}

/* ====================================================================
 * Type IV - FORCE INTERRUPT
 * ==================================================================== */

/**
 * @brief Provede FORCE INTERRUPT (0xD0..0xDF).
 *
 * Ukončí aktuální příkaz, přejde do Type I status mode.
 *  - 0xD0: terminace BEZ INTRQ (datasheet quirk, časté místo bugů).
 *  - 0xD8: okamžitý INTRQ (sticky - nezruší se čtením STATUS).
 *  - 0xD1..0xD7, 0xD9..0xDF: další masky (index pulse, ready transition)
 *    - zjednodušeně: jakákoliv hodnota s bit 3 nastaveným = INTRQ.
 *
 * Direction latch zůstává (přežívá Force Interrupt).
 *
 * Přerušený běžící příkaz typu II/III: podle datasheetu čip jen shodí BUSY
 * a ostatní bity nechá, takže S6 ochranu proti zápisu neukazuje (po čtení je
 * 0). Drží to pole wp_masked. Za běžící se počítá i multi-blok, který narazil
 * na konec stopy a jehož přechodný RNF program už přečetl: BUSY je v emulaci
 * shozené (pending_rnf_end), ale skutečný čip v té chvíli ještě hledá další
 * sektor (podle datasheetu, na stroji neměřeno). Čtení statusu proto wp_masked
 * nastaví předem. Disk BASIC MZ-2Z046 po posledním sektoru stopy čte status,
 * pošle 0xD0 a chce 0x00, jinak skončí chybou "FD1:Hardware error". Teprve
 * Force Interrupt bez běžícího příkazu
 * přepne status na typ I včetně S6. Spoléhá na to IPL ROM MZ-800: po přečtení
 * posledního sektoru přeruší multi-blokové čtení příkazem 0xD8 a chce status
 * 0x00, jinak hlásí "FD:Loading error" (0E5DDh až 0E5E9h).
 *
 * @param chip ukazatel na chip.
 * @param command true-bus hodnota příkazu (0xD0..0xDF).
 */
static void do_force_interrupt(st_WD279X *chip, uint8_t command)
{
    const struct st_FDDrive *drv = current_drive(chip);
    /* Ve status módu typu II/III je wp_masked nenulové jen po přečteném
     * přechodném konci stopy (viz wd279x_read_byte()). */
    chip->wp_masked = (chip->status_mode == WD279X_STATUS_MODE_TYPE_II_III
                       && ((chip->regSTATUS & WDST_BUSY) || chip->wp_masked)
                       && drv && drv->readonly) ? 1 : 0;
    chip->status_mode = WD279X_STATUS_MODE_TYPE_I;
    chip->data_counter = 0;
    chip->buffer_pos = 0;
    chip->multiblock_rw = 0;
    chip->reading_status_counter = 0;
    chip->pending_busy_status = 0;
    chip->pending_drq = 0;
    chip->pending_rnf_end = 0;
    /* Pozn.: waitForInt NEresetujeme - _old_ Force INT handler ho také
     * nereset (ř. 741-750 NEobsahuje `FDC->waitForInt = 0`). Reset by
     * způsobil race: CP/M dělá Force INT před novým commandem, OLD si
     * pamatuje throttle counter z předchozí sekvence → další INT fire
     * RYCHLEJI; NEW reset → musí čekat dalších 3 IORQs → INT fire pozdě
     * → CPU minul očekávaný IRQ → CP/M 4.1 HD vykolejí. */
    /* Reset regCOMMAND - symetrie s _old_ ř. 747 (FDC->COMMAND = 0x00).
     * Bez resetu by zbylá hodnota (např. WRITE SECTOR 0xA2) mohla aktivovat
     * HD Patch INT path v get_interrupt_state pokud by se data_counter
     * později (např. v jiné operaci) nastavil na > 0. */
    chip->regCOMMAND = 0x00;

    /* Status po Force Interrupt: vyčistíme všechny "operation" bity
     * (BUSY, DRQ, RNF, ...). HEAD_LOAD neseutjeme - viz do_type1. */
    chip->regSTATUS = 0x00;

    /* 0xD0 NEGENERUJE INTRQ. Pro ostatní hodnoty 0xD1..0xDF generuje. */
    if (command == 0xD0)
    {
        /* Sticky INTRQ se ruší přes 0xD0. */
        chip->intrq_active = 0;
    }
    else
    {
        /* 0xD8 a další = sticky INTRQ. */
        chip->intrq_active = 1;
    }
}

/* ====================================================================
 * Command dispatcher
 * ==================================================================== */

/**
 * @brief Rozhodne typ příkazu podle high nibble a zavolá příslušnou
 *        do_typeN() funkci.
 *
 * Vyhodnocení podle datasheet hodnot (true-bus):
 *  - 0x00..0x7F: Type I
 *  - 0x80..0xBF: Type II (READ/WRITE SECTOR)
 *  - 0xC0..0xCF: READ ADDRESS
 *  - 0xD0..0xDF: FORCE INTERRUPT
 *  - 0xE0..0xEF: READ TRACK (stub - vrátí NOT_READY)
 *  - 0xF0..0xFF: WRITE TRACK (formátování stopy)
 *
 * @param chip ukazatel na chip.
 * @param command true-bus hodnota příkazu.
 */
static void dispatch_command(st_WD279X *chip, uint8_t command)
{
    /* Druhá část bufferu začíná každým příkazem od nul: zbytek předchozího
     * sektoru 1024 B se nesmí dostat do snapshotu ani do otisku stavu. */
    memset(&chip->buffer[WD279X_BUFFER_BASE_SIZE], 0, WD279X_BUFFER_SIZE - WD279X_BUFFER_BASE_SIZE);

    /* Force Interrupt může přerušit běžící příkaz - dej ho jako první. */
    if ((command & 0xF0) == 0xD0)
    {
        do_force_interrupt(chip, command);
        return;
    }
    chip->wp_masked = 0;

    /* Reset INTRQ při příjmu non-FORCE příkazu (datasheet: zápis Command
     * resetuje INTRQ). Vyčistíme i pending DRQ flag - ten je vázán na
     * předchozí multi-block transition. */
    chip->intrq_active = 0;
    chip->reading_status_counter = 0;
    chip->pending_drq = 0;
    chip->pending_rnf_end = 0;

    if ((command & 0x80) == 0x00)
    {
        /* Type I (0x00..0x7F). */
        do_type1(chip, command);
    }
    else if ((command & 0xC0) == 0x80)
    {
        /* Type II R/W SECTOR (0x80..0xBF). */
        do_type2(chip, command);
    }
    else if ((command & 0xF0) == 0xC0)
    {
        /* READ ADDRESS (0xC0..0xCF). */
        do_read_address(chip);
    }
    else if ((command & 0xF0) == 0xF0)
    {
        /* WRITE TRACK (0xF0..0xFF) - formátování stopy. */
        do_write_track_setup(chip, command);
    }
    else
    {
        /* READ TRACK (0xE0..0xEF) - syntetický raw track stream.
         * Sharp software ho v praxi nepoužívá (FORMAT/COPY/INIT používají
         * WRITE TRACK + READ SECTOR), ale implementujeme pro kompletnost. */
        do_read_track_setup(chip, command);
    }
}

/* ====================================================================
 * Lifecycle
 * ==================================================================== */

void wd279x_init(st_WD279X *chip)
{
    if (!chip)
        return;
    struct st_FDDrive *saved_drives = chip->drives;
    const int *saved_hd_patch_ref = chip->hd_patch_ref;
    memset(chip, 0, sizeof(*chip));
    chip->drives = saved_drives; /* attach se volá zvlášť, init je idempotentní. */
    chip->hd_patch_ref = saved_hd_patch_ref; /* HW config ref přežívá init (jako drives). */
    wd279x_reset(chip);
}

void wd279x_reset(st_WD279X *chip)
{
    if (!chip)
        return;

    sfd800_reset(&chip->sfd800);
    chip->timed_stage = chip->force_mask = chip->last_ready = 0;
    chip->steps_remaining = 0;
    chip->deadline_us = chip->time_us = 0;
    chip->format_limit = 0;

    /* Reset registrů na poweron hodnoty (true-bus).
     * regSTATUS = 0: NOT_READY není sticky bit v regSTATUS, počítá se
     * live v build_type1_status() podle drive_is_ready(). */
    chip->regSTATUS = 0x00;
    chip->regCOMMAND = 0x00;
    chip->regTRACK = 0x00;
    chip->regSECTOR = 0x00;
    chip->regDATA = 0x00;

    chip->MOTOR = 0x00;
    chip->SIDE = 0x00;
    chip->DENSITY = 0x00;
    chip->EINT = 0x00;

    chip->buffer_pos = 0;
    chip->data_counter = 0;
    chip->current_sector_size = 0;

    chip->status_mode = WD279X_STATUS_MODE_TYPE_I;
    chip->multiblock_rw = 0;
    chip->direction_latch = +1; /* default po power-on: step-in. */
    chip->intrq_active = 0;
    chip->reading_status_counter = 0;
    chip->pending_busy_status = 0;
    chip->pending_drq = 0;
    chip->pending_rnf_end = 0;
    chip->waitForInt = 0;
    chip->positioned_sector = 0;
    chip->next_id_pos = 0;
    chip->wp_masked = 0;
    chip->positioned_track = 0;
    chip->positioned_side = 0;

    chip->write_track_stage = 0;
    chip->write_track_counter = 0;

    chip->rt_sectors = 0;
    chip->rt_sector_bytes = 0;
    chip->rt_ssize_code = 0;
    chip->rt_cached_sec_idx = -1;
    memset(chip->rt_sinfo, 0, sizeof(chip->rt_sinfo));
    memset(chip->rt_sec_ssize, 0, sizeof(chip->rt_sec_ssize));

    /* buffer obsah zachováváme - reset neresetuje datovou paměť. */
    /* drives pointer zachováme - attach je nezávislý na resetu. */
}

void wd279x_attach_drives(st_WD279X *chip, struct st_FDDrive *drives)
{
    if (!chip)
        return;
    chip->drives = drives;
}

/* ====================================================================
 * I/O handlers
 * ==================================================================== */

int wd279x_read_byte(st_WD279X *chip, int i_addroffset, uint8_t *io_data)
{
    if (!chip || !io_data)
        return 0;

    en_FDCPORT_OFFSET off = (en_FDCPORT_OFFSET)(i_addroffset & 0x07);

    switch (off)
    {
    case FDCPORT_CMDSTS:
    {
        /* Status read. Reset INTRQ (kromě sticky 0xD8 - tam zůstává). */

        uint8_t status;
        if (chip->status_mode == WD279X_STATUS_MODE_TYPE_I)
        {
            status = build_type1_status(chip);
        }
        else
        {
            /* Type II/III: vrátíme regSTATUS jak je. */
            status = chip->regSTATUS;
        }

        /* One-shot BUSY signaling po Type I příkazu - symetrie s _old_
         * STATUS_SCRIPT case 1. Sharp ROM po RESTORE/SEEK/STEP očekává
         * že první čtení status vrátí BUSY=1 (potvrzení že příkaz běží),
         * další čtení vrátí real status. Bez tohoto by ROM viděla BUSY=0
         * hned a interpretovala by to jako "command nezačal". */
        if (chip->pending_busy_status)
        {
            status |= WDST_BUSY;
            chip->pending_busy_status = 0;
        }

        /* One-shot "BUSY only" pro Type II multi-block sector transition.
         * Tento status read vrátí status jak je (= BUSY bez DRQ - byl tak
         * nastaven v DATA handleru), DALŠÍ status read uvidí BUSY+DRQ.
         * Symetrie s _old_ STATUS_SCRIPT case 2. Kritické pro CP/M 4.1 HD. */
        if (chip->pending_drq)
        {
            chip->pending_drq = 0;
            chip->regSTATUS |= WDST_T2_DRQ;
        }

        /* One-shot konec stopy v multi-block R/W: toto čtení vrátí
         * BUSY+RNF (0x11, už nastaveno v regSTATUS), všechna další čtení
         * uvidí čistý 0x00. Symetrie s _old_ STATUS_SCRIPT case 4. */
        if (chip->pending_rnf_end)
        {
            chip->pending_rnf_end = 0;
            chip->regSTATUS = 0x00;
            /* Skutečný čip tu ještě hledá další sektor (BUSY): následující
             * Force Interrupt nesmí ukázat ochranu proti zápisu, viz
             * do_force_interrupt(). */
            const struct st_FDDrive *eot_drv = current_drive(chip);
            chip->wp_masked = (eot_drv && eot_drv->readonly) ? 1 : 0;
        }

        *io_data = status;

        /* "10x čtení STATUS bez čtení DATA" pravidlo - simuluje konec
         * sektoru. Symetrie s _old_ wd279x_old.c ř. 1481:
         *   `if ((DATA_COUNTER == sector_size) && (COMMAND>>5 == 0x03))`
         *
         * Spouští se POUZE při startu READ SECTOR (data_counter ještě
         * == sector_size, nic nepřečteno) a POUZE pro READ SECTOR command
         * (true-bus 0x80..0x9F → high nibble 0x8/0x9 → >>5 == 0x04).
         *
         * MZ-800 BASIC po zápisu provádí ověření čtením sektoru v multi-
         * blokovém režimu, ale samotná data nečte a sleduje jen status -
         * timeout přepne na další sektor. cp/m 4.1 format4.com totéž
         * v single-bloku.
         *
         * Pozor: dříve NEW měl širší podmínku (= jakýkoli Type II/III
         * s DRQ) → fire mid-sector / pro WRITE → CP/M state corruption. */
        if (chip->data_counter == chip->current_sector_size
            && chip->current_sector_size > 0
            && (chip->regCOMMAND >> 5) == 0x04 /* READ SECTOR 0x80..0x9F */)
        {
            chip->reading_status_counter++;
            if (chip->reading_status_counter > 10)
            {
                chip->reading_status_counter = 0;
                /* Předčasné ukončení sektoru. */
                if (chip->multiblock_rw)
                {
                    /* Přechod na další sektor jako v multiblock R/W. */
                    chip->regSECTOR++;
                    struct st_FDDrive *drv = current_drive(chip);
                    if (!drv || !load_sector_into_buffer(chip, drv))
                    {
                        /* Konec stopy - přechodný RNF (1x BUSY+RNF, pak 0x00).
                         * Symetrie s _old_ STATUS_SCRIPT case 4. Viz též
                         * stejná cesta v DATA handleru a pole pending_rnf_end.
                         * Registr sektoru tu zůstává o 1 za posledním sektorem:
                         * MZ-800 disk BASIC (MZ-2Z046, 3A65h) po zápisu do
                         * posledního sektoru stopy čeká jeho číslo + 1 (17). */
                        chip->regSTATUS = WDST_BUSY | WDST_T2_RNF;
                        chip->pending_rnf_end = 1;
                        chip->intrq_active = 1;
                    }
                    else
                    {
                        chip->regSTATUS = WDST_BUSY | WDST_T2_DRQ;
                    }
                }
                else
                {
                    chip->regSTATUS = 0;
                    chip->data_counter = 0;
                    chip->intrq_active = 1;
                }
            }
        }
        /* Pozn.: counter se inkrementuje POUZE v conditional path
         * (start READ SECTOR + cmd match). Symetrie s _old_ ř. 1483
         * (kde increment je uvnitř `if ((DATA_COUNTER == sector_size)
         * && (COMMAND >> 5 == 0x03))`). Bez tohoto NEW akumuloval counter
         * i mid-sector → při následném sector startu premature transition. */
        break;
    }

    case FDCPORT_TRACK:
        /* Track read - reset HD Patch INT throttle (CPU obsluhuje request).
         * Symetrie s _old_ ř. 1347. */
        chip->waitForInt = 0;
        *io_data = chip->regTRACK;
        break;

    case FDCPORT_SECTOR:
        *io_data = chip->regSECTOR;
        break;

    case FDCPORT_DATA:
    {
        /* Data read. V běhu Type II READ vrací byty ze bufferu;
         * jinak echo regDATA. Reset HD Patch INT throttle (CPU obsluhuje
         * request). Symetrie s _old_ ř. 1679. */
        chip->reading_status_counter = 0;
        chip->waitForInt = 0;

        /* READ TRACK (0xE0..0xEF) - syntetizovaný byte stream z rt_synth_byte. */
        if ((chip->regCOMMAND & 0xF0) == 0xE0
            && chip->data_counter > 0)
        {
            uint8_t b = rt_synth_byte(chip);
            *io_data = b;
            chip->regDATA = b;
            chip->buffer_pos++;
            chip->data_counter--;
            if (chip->data_counter == 0)
            {
                /* End of track stream. */
                chip->regSTATUS = 0;
                chip->intrq_active = 1;
            }
            else
            {
                chip->regSTATUS = WDST_BUSY | WDST_T2_DRQ;
            }
            break;
        }

        if (chip->status_mode == WD279X_STATUS_MODE_TYPE_II_III
            && chip->data_counter > 0)
        {
            *io_data = chip->buffer[chip->buffer_pos];
            chip->regDATA = chip->buffer[chip->buffer_pos];
            chip->buffer_pos++;
            chip->data_counter--;

            if (chip->data_counter == 0)
            {
                /* Konec sektoru. */
                if (chip->multiblock_rw)
                {
                    /* Přechod na další sektor. */
                    chip->regSECTOR++;
                    struct st_FDDrive *drv = current_drive(chip);
                    if (!drv || !load_sector_into_buffer(chip, drv))
                    {
                        /* Konec stopy - další sektor v pořadí neexistuje.
                         * Vrať RNF PŘECHODNĚ: 1x BUSY+RNF (0x11), pak 0x00.
                         * Symetrie s _old_ STATUS_SCRIPT case 4. Trvalý RNF
                         * (BUSY=0, sticky) by MZ-800 disk BASIC interpretoval
                         * jako "command complete + Record Not Found" =
                         * FD1:Unformat error při čtení adresáře multi-blokem. */
                        chip->regSECTOR--;
                        chip->regSTATUS = WDST_BUSY | WDST_T2_RNF;
                        chip->pending_rnf_end = 1;
                        chip->intrq_active = 1;
                    }
                    else
                    {
                        /* Multi-block sector transition: BUSY only první
                         * status read, pak BUSY+DRQ. Symetrie s _old_
                         * STATUS_SCRIPT case 2. Bez toho CP/M 4.1 HD
                         * boot se vykolejí hned na začátku. */
                        chip->regSTATUS = WDST_BUSY;
                        chip->pending_drq = 1;
                    }
                }
                else
                {
                    /* Single sector - konec přenosu. */
                    chip->regSTATUS = 0;
                    chip->intrq_active = 1;
                }
            }
            else
            {
                /* Stále data k odběru. */
                chip->regSTATUS = WDST_BUSY | WDST_T2_DRQ;
            }
        }
        else
        {
            /* Echo posledního zápisu. */
            *io_data = chip->regDATA;
        }
        break;
    }

    case FDCPORT_MOTOR:
    case FDCPORT_SIDE:
    case FDCPORT_DENSITY:
    case FDCPORT_EINT:
        /* Latch ports - return floating bus 0xFF.
         * [neověřeno] - WD279x datasheet popisuje pouze 4 registry. */
        *io_data = 0xFF;
        break;

    default:
        *io_data = 0xFF;
        break;
    }

    return 0;
}

int wd279x_write_byte(st_WD279X *chip, int i_addroffset, uint8_t *io_data)
{
    if (!chip || !io_data)
        return 0;

    en_FDCPORT_OFFSET off = (en_FDCPORT_OFFSET)(i_addroffset & 0x07);

    switch (off)
    {
    case FDCPORT_CMDSTS:
        /* Command write - reset HD Patch INT throttle (CPU právě
         * obslouží request), pak dispatch. Symetrie s _old_ ř. 1288. */
        chip->waitForInt = 0;
        chip->regCOMMAND = *io_data;
        dispatch_command(chip, *io_data);
        break;

    case FDCPORT_TRACK:
        /* CP/M 1.4 quirk: CP/M testuje aktuální stopu tak, že do Track
         * registru zapíše 0x00 a hned ho čte zpět - očekává, že tam
         * uvidí aktuální stopu mechaniky. Pokud bychom zápis 0x00
         * akceptovali, CP/M by Track 0x00 viděla jako "stopa 0" a
         * neustále seekovala. Sharp ROM tento test obchází tak, že
         * zápis cílového Track Reg = 0 zakážeme.
         *
         * V _new_ chipu pracujeme s true-bus hodnotami (BUS xlate
         * invertuje offsety 0..3), takže true 0x00 odpovídá zápisu
         * 0xFF na fyzické sběrnici - což je přesně sekvence kterou
         * CP/M 1.4 generuje.
         *
         * Reference: wd279x_old.c řádky 1308-1325, knowledge base
         * 16-floppy.md. Symetrie s _old_ filtrem
         * `if (*io_data != 0xff)`. */
        if (*io_data == 0x00 && !chip->wd1773)
        {
            /* CP/M 1.4 quirk - zápis ignorován, regTRACK beze změny. */
            break;
        }
        chip->regTRACK = *io_data;
        break;

    case FDCPORT_SECTOR:
        chip->regSECTOR = *io_data;
        break;

    case FDCPORT_DATA:
    {
        chip->reading_status_counter = 0;
        /* DATA write - reset HD Patch INT throttle. Symetrie s _old_
         * ř. 1347-1351: deaktivace /INT po obsluze data byte. Bez tohoto
         * waitForInt zůstane > 2, INT fire HNED po EI → CP/M ISR loop
         * trapuje (race condition popisovaná uživatelem). */
        chip->waitForInt = 0;

        /* Pokud běží WRITE TRACK (formátování), předáme byte state machine.
         * Symetrie s _old_ ř. 1357-1359 (FDC->COMMAND == 0x0f || 0x0b). */
        if ((chip->regCOMMAND & 0xF0) == 0xF0)
        {
            do_write_track_byte(chip, *io_data);
            break;
        }

        /* Pokud běží Type II WRITE SECTOR, routuj do bufferu. */
        if (chip->status_mode == WD279X_STATUS_MODE_TYPE_II_III
            && chip->data_counter > 0
            && (chip->regCOMMAND & 0xE0) == 0xA0) /* WRITE SECTOR 0xA0..0xBF */
        {
            chip->buffer[chip->buffer_pos] = *io_data;
            chip->buffer_pos++;
            chip->data_counter--;

            if (chip->data_counter == 0)
            {
                /* Buffer plný - zapiš sektor. */
                struct st_FDDrive *drv = current_drive(chip);
                if (!drv || !flush_buffer_to_sector(chip, drv))
                {
                    chip->regSTATUS = WDST_T2_RNF;
                    chip->intrq_active = 1;
                }
                else if (chip->multiblock_rw)
                {
                    /* Další sektor. */
                    chip->regSECTOR++;
                    /* Pro WRITE potřebujeme jen velikost nového sektoru,
                     * data zapíše ROM. */
                    uint8_t abstrack = compute_abstrack(drv, chip->regTRACK, chip->SIDE & 0x01);
                    uint32_t sec_offset = 0;
                    uint16_t ssize_bytes = 0;
                    if (abstrack == 0xFF
                        || EXIT_SUCCESS != dsk_read_short_sector_info(&drv->handler, NULL, NULL,
                                                                       abstrack, chip->regSECTOR,
                                                                       &sec_offset, &ssize_bytes)
                        || ssize_bytes == 0
                        || ssize_bytes > WD279X_BUFFER_SIZE)
                    {
                        /* Konec stopy - další sektor v pořadí neexistuje.
                         * Stejně jako při čtení vrať RNF PŘECHODNĚ: 1x
                         * BUSY+RNF (0x11), pak 0x00 (pending_rnf_end).
                         * MZ-800 disk BASIC zapisuje soubor multi-blokem
                         * a po každém sektoru čte stav a čeká BUSY (BASIC
                         * z diskety DISK13 sbírky mz-sw-atlas: 3EB5h
                         * IN A,(D8h) / RRA / JP C,3F61h); bez BUSY končil
                         * SAVE přes hranici stopy chybou FD1:Unformat error
                         * a soubor se na disketu nezapsal. Zápis posledního
                         * sektoru je v obrazu už hotový. */
                        chip->regSECTOR--;
                        chip->regSTATUS = WDST_BUSY | WDST_T2_RNF;
                        chip->pending_rnf_end = 1;
                        chip->intrq_active = 1;
                    }
                    else
                    {
                        chip->current_sector_size = ssize_bytes;
                        chip->data_counter = ssize_bytes;
                        chip->buffer_pos = 0;
                        /* Multi-block WRITE sector transition: BUSY only
                         * první status read, pak BUSY+DRQ. Symetrie s READ. */
                        chip->regSTATUS = WDST_BUSY;
                        chip->pending_drq = 1;
                    }
                }
                else
                {
                    chip->regSTATUS = 0;
                    chip->intrq_active = 1;
                }
            }
            else
            {
                chip->regSTATUS = WDST_BUSY | WDST_T2_DRQ;
            }
        }
        else
        {
            /* Mimo aktivní WRITE - jen ulož do regDATA (SEEK target, atd.). */
            chip->regDATA = *io_data;
        }
        break;
    }

    case FDCPORT_MOTOR:
        /* Replikace _old_ chování:
         *  - bit 2 (EDR) = 1 → bity 0,1 (drive ID) se přijmou + bit 7
         *  - bit 2 = 0 → drive ID se nemění, mění se jen motor (bit 7) */
        if (*io_data & 0x04)
        {
            chip->MOTOR = (uint8_t)(*io_data & 0x83);
        }
        else
        {
            if (*io_data & 0x80)
                chip->MOTOR |= 0x80;
            else
                chip->MOTOR &= 0x03;
        }
        break;

    case FDCPORT_SIDE:
        chip->SIDE = *io_data & 0x01;
        break;

    case FDCPORT_DENSITY:
        chip->DENSITY = *io_data & 0x01;
        break;

    case FDCPORT_EINT:
        /* HD Patch obvod buď je nebo není osazen v reálném HW. Pokud
         * hd_patch == 0 (= raw / unpatched řadič) nebo ref není napojen,
         * port 0xDF nemá efekt - chip->EINT zůstává 0, čímž
         * wd279x_get_interrupt_state vždy vrátí 0 (= žádný HD Patch INT
         * nikdy nefire). hd_patch je per-instance (vlastní st_FDC). */
        if (!chip->hd_patch_ref || !*chip->hd_patch_ref)
        {
            chip->EINT = 0;
            chip->intrq_active = 0;
            chip->waitForInt = 0;
            break;
        };
        chip->EINT = *io_data & 0x01;
        /* Pokud HD Patch INT režim zakázán, zruš sticky INTRQ + throttle. */
        if (!chip->EINT)
        {
            chip->intrq_active = 0;
            chip->waitForInt = 0;
        }
        break;

    default:
        break;
    }

    return 0;
}

#define WD1773_REV_US 200000u
#define WD1773_INDEX_US 4000u

static unsigned wd1773_byte_us(const st_WD279X *chip)
{
    return chip->sfd800.single_density ? 64 : 32;
}

static unsigned wd1773_phase(const st_WD279X *chip)
{
    return chip->time_us % WD1773_REV_US;
}

static void wd1773_complete(st_WD279X *chip, uint8_t status)
{
    chip->timed_stage = WD1773_IDLE;
    chip->regSTATUS = status;
    chip->intrq_active = 1;
    chip->data_counter = 0;
}

static int wd1773_physical_track(const st_WD279X *chip)
{
    const int drive = sfd800_drive(&chip->sfd800);
    return drive < 0 ? 0 : chip->head_track[drive];
}

static void wd1773_schedule_step(st_WD279X *chip)
{
    static const unsigned step_us[] = {6000, 12000, 20000, 30000};
    const unsigned kind = chip->regCOMMAND >> 4;
    const int drive = sfd800_drive(&chip->sfd800);
    const int next = wd1773_physical_track(chip) + chip->direction_latch;
    /* The pulse precedes the BUSY delay. Force Interrupt cannot undo it. */
    if (drive >= 0 && next >= 0 && next <= 255)
        chip->head_track[drive] = (uint8_t)next;
    if (kind == 0 && next <= 0) chip->regTRACK = 0;
    else if (kind <= 1 || (chip->regCOMMAND & 0x10))
        chip->regTRACK = next < 0 && drive >= 0 ? 0 : (uint8_t)(chip->regTRACK + chip->direction_latch);
    --chip->steps_remaining;
    chip->deadline_us += step_us[chip->regCOMMAND & 3];
    if (!chip->steps_remaining && (chip->regCOMMAND & 4)) chip->deadline_us += 30000u;
}

static bool wd1773_track_info(st_WD279X *chip, st_DSK_SHORT_TRACK_INFO *info)
{
    struct st_FDDrive *drive = current_drive(chip);
    if (!drive_is_ready(chip)) return false;
    const uint8_t track = compute_abstrack(drive, (uint8_t)wd1773_physical_track(chip), chip->SIDE);
    if (track == 0xff || dsk_read_short_track_info(&drive->handler, NULL, track, info) != EXIT_SUCCESS)
        return false;
    /* A zero recording mode in a CPC DSK header is unspecified. */
    uint8_t mode = 0;
    st_DSK_SHORT_IMAGE_INFO image;
    if (dsk_read_short_image_info(&drive->handler, &image) != EXIT_SUCCESS) return false;
    const uint32_t offset = dsk_image_track_offset(&image, track);
    if (!offset) return false;
    if (dsk_read_on_offset(&drive->handler, offset + 0x13, &mode, 1) != EXIT_SUCCESS) return false;
    return mode == 0 || mode == (chip->sfd800.single_density ? 1 : 2);
}

static uint32_t wd1773_sector_id(st_WD279X *chip, st_DSK_SECTOR_INFO *id)
{
    struct st_FDDrive *drive = current_drive(chip);
    if (!drive) return 0;
    const uint8_t slot = compute_abstrack(drive, (uint8_t)wd1773_physical_track(chip), chip->SIDE);
    st_DSK_SHORT_IMAGE_INFO image;
    st_DSK_TRACK_HEADER_INFO track;
    if (slot == 0xff || dsk_read_short_image_info(&drive->handler, &image) != EXIT_SUCCESS ||
        dsk_tools_read_track_header_info(&drive->handler, slot, &track) != EXIT_SUCCESS) return 0;
    const uint32_t offset = dsk_image_track_offset(&image, slot);
    if (!offset) return 0;
    for (unsigned i = 0; i < track.sectors; ++i) {
        const st_DSK_SECTOR_INFO *field = &track.sinfo[i];
        if (field->sector != chip->regSECTOR) continue;
        if (field->track != chip->regTRACK ||
            ((chip->regCOMMAND & 2) && field->side != ((chip->regCOMMAND >> 3) & 1))) return 0;
        *id = *field;
        return offset + 0x18 + i * 8;
    }
    return 0;
}

static unsigned wd1773_search_delay(st_WD279X *chip, uint8_t command)
{
    st_DSK_SHORT_TRACK_INFO info;
    if ((command & 0xe0u) == 0xe0u) return WD1773_REV_US - wd1773_phase(chip);
    if (wd1773_track_info(chip, &info) && info.sectors) {
        const unsigned width = WD1773_REV_US / info.sectors;
        const unsigned phase = wd1773_phase(chip);
        if ((command & 0xf0u) == 0xc0u) return width - phase % width;
        for (unsigned i = 0; i < info.sectors; ++i) {
            if (info.sinfo[i] == chip->regSECTOR)
                return (i * width + WD1773_REV_US - phase) % WD1773_REV_US + 600u;
        }
    }
    return 5 * WD1773_REV_US;
}

static void wd1773_start(st_WD279X *chip, uint8_t command)
{
    if ((command & 0xf0u) == 0xd0u) {
        if (!(chip->regSTATUS & WDST_BUSY)) chip->status_mode = WD279X_STATUS_MODE_TYPE_I;
        chip->regCOMMAND = command;
        chip->force_mask = command & 15;
        uint8_t status = chip->regSTATUS & (uint8_t)~(WDST_BUSY | WDST_T2_DRQ);
        if (chip->timed_stage == WD1773_SECTOR_CRC) status &= (uint8_t)~WDST_T2_CRC_ERR;
        wd1773_complete(chip, status);
        chip->intrq_active = !!(command & 8);
        return;
    }
    if (chip->regSTATUS & WDST_BUSY) return;
    chip->force_mask = chip->intrq_active = 0;
    chip->regCOMMAND = command;
    chip->regSTATUS = WDST_BUSY;
    chip->data_counter = chip->buffer_pos = 0;
    chip->pending_busy_status = chip->pending_drq = chip->pending_rnf_end = 0;

    if (command < 0x80) {
        const unsigned kind = command >> 4;
        const int physical = wd1773_physical_track(chip);
        unsigned steps = 1;
        if (kind == 0) {
            chip->direction_latch = -1;
            steps = (unsigned)physical;
            chip->regTRACK = steps ? 0xff : 0;
        } else if (kind == 1) {
            const int delta = (int)chip->regDATA - chip->regTRACK;
            steps = (unsigned)abs(delta);
            if (delta) chip->direction_latch = delta > 0 ? 1 : -1;
        } else {
            if (kind == 4 || kind == 5) chip->direction_latch = 1;
            if (kind == 6 || kind == 7) chip->direction_latch = -1;
        }
        chip->steps_remaining = (uint8_t)steps;
        chip->deadline_us = chip->time_us;
        if (steps) wd1773_schedule_step(chip);
        else if (command & 4) chip->deadline_us += 30000u;
        chip->status_mode = WD279X_STATUS_MODE_TYPE_I;
        chip->timed_stage = WD1773_STEP;
        return;
    }

    chip->status_mode = WD279X_STATUS_MODE_TYPE_II_III;
    if (!drive_is_ready(chip)) {
        wd1773_complete(chip, WDST_NOT_READY);
        return;
    }
    const unsigned kind = command >> 4;
    if ((kind == 0xa || kind == 0xb || kind == 0xf) && current_drive(chip)->readonly) {
        wd1773_complete(chip, WDST_T2_WP);
        return;
    }
    chip->timed_stage = WD1773_SEARCH;
    chip->deadline_us = chip->time_us + wd1773_search_delay(chip, command) +
                        ((command & 4) ? 30000u : 0u);
}

static void wd1773_found_field(st_WD279X *chip)
{
    if (!drive_is_ready(chip)) {
        wd1773_complete(chip, WDST_NOT_READY);
        return;
    }
    const uint8_t command = chip->regCOMMAND;
    st_DSK_SHORT_TRACK_INFO info;
    if ((command & 0xf0u) == 0xf0u) {
        /* SFD800 uses an entire index-to-index stream. The sector-image
         * formatter must validate it before changing the backing medium. */
        chip->timed_stage = WD1773_FORMAT;
        chip->regSTATUS = WDST_BUSY | WDST_T2_DRQ;
        chip->format_limit = chip->deadline_us + WD1773_REV_US;
        chip->deadline_us += wd1773_byte_us(chip);
        return;
    }
    if (!wd1773_track_info(chip, &info) ||
        ((command & 0xc0u) == 0x80u && chip->regTRACK != wd1773_physical_track(chip))) {
        wd1773_complete(chip, WDST_T2_RNF);
        return;
    }
    if ((command & 0xf0u) == 0xe0u) {
        chip->data_counter = (uint16_t)wd1773_read_track(chip, (uint8_t)wd1773_physical_track(chip));
        if (!chip->data_counter) {
            wd1773_complete(chip, WDST_T2_RNF);
            return;
        }
        chip->timed_stage = WD1773_STREAM;
        chip->regSTATUS = WDST_BUSY | WDST_T2_DRQ;
        chip->deadline_us += wd1773_byte_us(chip);
        return;
    }
    st_DSK_SECTOR_INFO id = {0};
    if ((command & 0xc0u) == 0x80u && !wd1773_sector_id(chip, &id)) {
        wd1773_complete(chip, WDST_T2_RNF);
        return;
    }
    const uint8_t track_register = chip->regTRACK;
    chip->regTRACK = (uint8_t)wd1773_physical_track(chip);
    dispatch_command(chip, command);
    chip->regTRACK = track_register;
    if (!(chip->regSTATUS & WDST_BUSY)) {
        wd1773_complete(chip, chip->regSTATUS);
        return;
    }
    if ((command & 0xf0u) == 0xc0u) {
        const uint16_t crc = wd1773_field_crc(chip->sfd800.single_density, 0xfe, chip->buffer, 4);
        chip->buffer[4] = crc >> 8;
        chip->buffer[5] = crc & 0xff;
    }
    if ((command & 0xe0u) == 0x80u && (id.fdc_sts2 & 0x40)) chip->regSTATUS |= WDST_T2_RTYPE;
    chip->timed_stage = WD1773_STREAM;
    chip->deadline_us += wd1773_byte_us(chip);
}

static void wd1773_format_byte(st_WD279X *chip, uint8_t value)
{
    if (chip->buffer_pos >= sizeof(chip->format_data)) {
        wd1773_complete(chip, WDST_T2_RTYPE);
        return;
    }
    chip->format_data[chip->buffer_pos++] = value;
    chip->regSTATUS &= (uint8_t)~WDST_T2_DRQ;
    if (value == 0xf7) chip->deadline_us += wd1773_byte_us(chip);
}

static void wd1773_finish_format(st_WD279X *chip)
{
    const bool saved = !(chip->regSTATUS & WDST_T2_LOST_DATA) &&
        wd1773_save_track(chip, (uint8_t)wd1773_physical_track(chip));
    wd1773_complete(chip, (chip->regSTATUS & WDST_T2_LOST_DATA) | (saved ? 0 : WDST_T2_RTYPE));
}

static void wd1773_finish_sector(st_WD279X *chip, bool write)
{
    const uint8_t status = chip->regSTATUS;
    if (status & (write ? WDST_T2_RTYPE : WDST_T2_CRC_ERR)) {
        wd1773_complete(chip, status & (uint8_t)~WDST_BUSY);
    } else if (chip->pending_rnf_end) {
        chip->pending_rnf_end = 0;
        chip->intrq_active = 0;
        chip->timed_stage = WD1773_RNF;
        chip->regSTATUS = WDST_BUSY | (status & WDST_T2_LOST_DATA);
        chip->deadline_us += 5 * WD1773_REV_US;
    } else if (chip->pending_drq) {
        chip->pending_drq = 0;
        st_DSK_SECTOR_INFO id;
        if (!wd1773_sector_id(chip, &id)) {
            chip->timed_stage = WD1773_RNF;
            chip->deadline_us += 5 * WD1773_REV_US;
        } else {
            chip->timed_stage = WD1773_STREAM;
            chip->regSTATUS &= (uint8_t)~WDST_T2_RTYPE;
            if (!write && (id.fdc_sts2 & 0x40)) chip->regSTATUS |= WDST_T2_RTYPE;
            chip->deadline_us += wd1773_search_delay(chip, chip->regCOMMAND);
        }
    } else if (!(status & WDST_BUSY) || chip->timed_stage == WD1773_SECTOR_CRC) {
        wd1773_complete(chip, status & (uint8_t)~WDST_BUSY);
    }
}

static void wd1773_consume(st_WD279X *chip, bool write, uint8_t *value)
{
    const unsigned kind = chip->regCOMMAND >> 4;
    const bool writing = kind == 0xa || kind == 0xb || kind == 0xf;
    if (writing != write || !(chip->regSTATUS & WDST_T2_DRQ)) return;
    if (chip->timed_stage == WD1773_FORMAT) {
        wd1773_format_byte(chip, *value);
        return;
    }
    if (chip->timed_stage != WD1773_STREAM) return;
    const uint8_t lost = chip->regSTATUS & WDST_T2_LOST_DATA;
    if (kind == 0xe) {
        chip->regDATA = *value = chip->format_data[chip->buffer_pos++];
        chip->regSTATUS &= (uint8_t)~WDST_T2_DRQ;
        if (!--chip->data_counter) wd1773_complete(chip, lost);
        return;
    }
    const bool end_of_sector = (kind >= 8 && kind <= 0xb && chip->data_counter == 1);
    st_DSK_SECTOR_INFO id;
    const uint32_t descriptor = end_of_sector ? wd1773_sector_id(chip, &id) : 0;
    uint8_t field_status = write ? 0 : chip->regSTATUS & WDST_T2_RTYPE;
    const uint8_t track_register = chip->regTRACK;
    chip->regTRACK = (uint8_t)wd1773_physical_track(chip);
    if (write) wd279x_write_byte(chip, FDCPORT_DATA, value);
    else wd279x_read_byte(chip, FDCPORT_DATA, value);
    chip->regTRACK = track_register;
    if (descriptor && write && !(chip->regSTATUS & (WDST_T2_WP | WDST_T2_RTYPE))) {
        const uint8_t statuses[] = {id.fdc_sts1 & (uint8_t)~0x20,
            (id.fdc_sts2 & (uint8_t)~0x60) | ((chip->regCOMMAND & 1) ? 0x40 : 0)};
        if (statuses[0] != id.fdc_sts1 || statuses[1] != id.fdc_sts2) {
            if (dsk_write_on_offset(&current_drive(chip)->handler, descriptor + 4, statuses, sizeof(statuses)) != EXIT_SUCCESS)
                field_status |= WDST_T2_RTYPE;
            else
                MEDIA_WRITES_NOTE();
        }
    } else if (descriptor && !write && ((id.fdc_sts1 | id.fdc_sts2) & 0x20)) {
        field_status |= WDST_T2_CRC_ERR;
    }
    chip->regSTATUS = (uint8_t)((chip->regSTATUS & ~WDST_T2_DRQ) | lost | field_status);
    if (!write && end_of_sector) {
        /* The last data DRQ precedes the two on-disk CRC bytes. The
         * deadline already points to the end of the first CRC byte. */
        chip->regSTATUS = (uint8_t)(WDST_BUSY | lost | field_status);
        chip->intrq_active = 0;
        chip->timed_stage = WD1773_SECTOR_CRC;
        chip->deadline_us += wd1773_byte_us(chip);
        return;
    }
    wd1773_finish_sector(chip, write);
}

void wd1773_advance(st_WD279X *chip, uint32_t now)
{
    const bool ready = drive_is_ready(chip);
    if ((!chip->last_ready && ready && (chip->force_mask & 1u)) ||
        (chip->last_ready && !ready && (chip->force_mask & 2u)) ||
        (ready && (chip->force_mask & 4u) && now / WD1773_REV_US != chip->time_us / WD1773_REV_US))
        chip->intrq_active = 1;
    chip->last_ready = ready;
    chip->time_us = now;
    while (chip->timed_stage && (int32_t)(now - chip->deadline_us) >= 0) {
        if (chip->timed_stage == WD1773_STEP) {
            if (chip->steps_remaining) {
                wd1773_schedule_step(chip);
                continue;
            }
            const unsigned cmd = chip->regCOMMAND;
            st_DSK_SHORT_TRACK_INFO info;
            const bool verify_error = (cmd & 4) &&
                (!wd1773_track_info(chip, &info) || chip->regTRACK != wd1773_physical_track(chip));
            wd1773_complete(chip, verify_error ? WDST_T1_SEEK_ERR : 0);
        } else if (chip->timed_stage == WD1773_SEARCH) {
            wd1773_found_field(chip);
        } else if (chip->timed_stage == WD1773_RNF) {
            wd1773_complete(chip, WDST_T2_RNF | (chip->regSTATUS & WDST_T2_LOST_DATA));
        } else if (chip->timed_stage == WD1773_SECTOR_CRC) {
            if (ready) wd1773_finish_sector(chip, false);
            else wd1773_complete(chip, WDST_NOT_READY);
        } else {
            const uint32_t previous = chip->deadline_us;
            if (!ready) {
                wd1773_complete(chip, WDST_NOT_READY);
                break;
            }
            if (chip->timed_stage == WD1773_FORMAT &&
                (int32_t)(previous - chip->format_limit) >= 0) {
                wd1773_finish_format(chip);
                break;
            }
            if (chip->regSTATUS & WDST_T2_DRQ) {
                const unsigned kind = chip->regCOMMAND >> 4;
                uint8_t zero = 0;
                chip->regSTATUS |= WDST_T2_LOST_DATA;
                if ((kind == 0xa || kind == 0xb || kind == 0xf) && !chip->buffer_pos) {
                    wd1773_complete(chip, WDST_T2_LOST_DATA);
                    break;
                }
                wd1773_consume(chip, kind == 0xa || kind == 0xb || kind == 0xf, &zero);
            }
            if ((chip->timed_stage == WD1773_STREAM || chip->timed_stage == WD1773_FORMAT) &&
                chip->deadline_us == previous) {
                chip->regSTATUS |= WDST_T2_DRQ;
                chip->deadline_us += wd1773_byte_us(chip);
            }
        }
    }
}

static uint8_t wd1773_status(st_WD279X *chip)
{
    uint8_t status = chip->regSTATUS & (uint8_t)~WDST_NOT_READY;
    if (chip->timed_stage == WD1773_SECTOR_CRC) status &= (uint8_t)~WDST_T2_CRC_ERR;
    if (!drive_is_ready(chip)) status |= WDST_NOT_READY;
    if (chip->status_mode == WD279X_STATUS_MODE_TYPE_I) {
        status &= (uint8_t)~(WDST_T1_TRACK0 | WDST_T1_INDEX | WDST_T1_WP);
        if (sfd800_drive(&chip->sfd800) >= 0 && !wd1773_physical_track(chip)) status |= WDST_T1_TRACK0;
        if (drive_is_ready(chip) && wd1773_phase(chip) < WD1773_INDEX_US) status |= WDST_T1_INDEX;
        const struct st_FDDrive *drive = current_drive(chip);
        if (drive && drive->mounted && drive->readonly) status |= WDST_T1_WP;
    }
    return status;
}

uint8_t wd1773_read(st_WD279X *chip, unsigned port)
{
    switch (port & 3u) {
    case 0:
        if (!(chip->force_mask & 8u)) chip->intrq_active = 0;
        return wd1773_status(chip);
    case 1: return chip->regTRACK;
    case 2: return chip->regSECTOR;
    default: {
        uint8_t value = chip->regDATA;
        wd1773_consume(chip, false, &value);
        return value;
    }
    }
}

void wd1773_write(st_WD279X *chip, unsigned port, uint8_t value)
{
    switch (port & 3u) {
    case 0: wd1773_start(chip, value); break;
    case 1: if (!chip->timed_stage) chip->regTRACK = value; break;
    case 2: if (!chip->timed_stage) chip->regSECTOR = value; break;
    default:
        chip->regDATA = value;
        wd1773_consume(chip, true, &value);
        break;
    }
}

void wd1773_board_write(st_WD279X *chip, unsigned select, uint8_t value)
{
    const st_SFD800 old = chip->sfd800;
    sfd800_latch(&chip->sfd800, select, value);
    chip->MOTOR = chip->sfd800.drive_latch;
    chip->SIDE = chip->sfd800.side;
    chip->DENSITY = chip->sfd800.single_density;
    if (memcmp(&old, &chip->sfd800, sizeof(old))) {
        chip->next_id_pos = 0;
        if (chip->timed_stage) wd1773_complete(chip, drive_is_ready(chip) ? WDST_T2_RNF : WDST_NOT_READY);
    }
    wd1773_advance(chip, chip->time_us);
}

void wd1773_media_removed(st_WD279X *chip, unsigned drive)
{
    if (!chip->wd1773 || sfd800_drive(&chip->sfd800) != (int)drive) return;
    if (chip->timed_stage) wd1773_complete(chip, WDST_NOT_READY);
    wd1773_advance(chip, chip->time_us);
}

int wd279x_get_interrupt_state(st_WD279X *chip)
{
    if (chip && chip->wd1773) return 0;
    if (!chip)
        return 0;

    /* HD Patch INT logika: aktivuje /INT signál když je EINT režim
     * povolen (port 0xDFh = 1) a chip má pendingí data transfer
     * vyžadující obsluhu CPU.
     *
     * Symetrie s wd279x_old_check_interrupt (wd279x_old.c ř. 1871+):
     *  - bez EINT režimu: žádný INT (waitForInt reset)
     *  - během Type II R/W SECTOR (true-bus 0x80..0xBF) s pending DATA
     *  - během READ ADDRESS (true-bus 0xC0..0xCF) s pending DATA
     *  - během WRITE TRACK 0xF0 / 0xF4 (= _old_ COMMAND 0x0F / 0x0B)
     *
     * Throttling waitForInt: INT se vystaví až po >2 po sobě jdoucích
     * checks - radič nesignalizuje konstantně, ale občasným pulsem.
     * Reset waitForInt se děje při Command write, Track read, Data read
     * a EINT off (viz wd279x_write_byte / wd279x_read_byte). */
    /* HD Patch obvod absent v HW (hd_patch == 0 nebo ref nenapojen) -
     * žádný HD Patch INT nikdy nefire. Tato kontrola je defensive proti
     * race kdy user vypne hd_patch za běhu po předchozím nastavení EINT=1
     * - chip->EINT by zůstal 1 do dalšího reset, INT by stále fire.
     * hd_patch je per-instance (vlastní st_FDC). */
    if (!chip->hd_patch_ref || !*chip->hd_patch_ref)
    {
        return 0;
    };

    if (!chip->EINT)
    {
        /* Pozn.: waitForInt NEresetujeme - musíme být symetrický s _old_
         * (wd279x_old.c ř. 1873 `if (!FDC->EINT) return 0;` bez resetu).
         * Reset by způsobil race: CP/M 4.1 dělá EINT off→on toggle pro
         * reset stavu, OLD si pamatuje waitForInt → další INT fire IHNED,
         * NEW reset → musí čekat dalších 3 IORQs → INT pozdě → CPU
         * pokračuje bez očekávaného IRQ → drift +10900 pxclk → vykolejí
         * CP/M 4.1 HD boot. Reset waitForInt se musí dít EXPLICITNĚ při:
         * WRITE EINT=0, WRITE CMDSTS, READ TRACK, READ DATA - tam to máme. */
        return 0;
    }

    int needs_int = 0;

    if (chip->data_counter)
    {
        uint8_t cmd_high = (uint8_t)(chip->regCOMMAND >> 5);
        /* 100x = READ SECTOR 0x80..0x9F, 101x = WRITE SECTOR 0xA0..0xBF */
        if (cmd_high == 0x04 || cmd_high == 0x05)
        {
            needs_int = 1;
        }
        /* READ ADDRESS 0xC0..0xCF (high nibble == 0xC) */
        else if ((chip->regCOMMAND & 0xF0) == 0xC0)
        {
            needs_int = 1;
        }
        /* READ TRACK 0xE0..0xEF (high nibble == 0xE) - streaming raw bytes,
         * INT pro každý byte ready event jako u Type II. */
        else if ((chip->regCOMMAND & 0xF0) == 0xE0)
        {
            needs_int = 1;
        }
    }

    /* WRITE TRACK varianty - vždy (i bez DATA_COUNTER, ROM se opírá
     * o INT pro obsluhu formátování stopy). */
    if (chip->regCOMMAND == 0xF0 || chip->regCOMMAND == 0xF4)
    {
        needs_int = 1;
    }

    if (needs_int)
    {
        chip->waitForInt++;
        /* Threshold: počet po sobě jdoucích check_interrupt() volání před
         * aktivací /INT. Symetrie s _old_ ř. 1882 (`waitForInt > 2`).
         * CP/M 4.1 HD patch race condition: ROM dělá `EI` PŘED tím, než
         * dokončí instalaci ISR rutiny. Pokud INT fire moc rychle (= před
         * dokončením ISR setup), CP/M crashne. Threshold dává delay. */
        if (chip->waitForInt > 2)
        {
            return 1;
        }
    }

    return 0;
}

/* ========================================================================= */
/* Debug/UI mirror API - side-effect free čtení registrů.                    */
/*                                                                           */
/* Použité v io_catalog.c read_value() callbacích pro IO Ports debug okno.   */
/* Mirror funkce NESMÍ modifikovat žádný field st_WD279X. Konvence:          */
/*  - status: rebuild přes build_type1_status() pro Type I, jinak regSTATUS  */
/*  - track / sector: surová hodnota registru                                */
/*  - data registr NEMÁ mirror - real read posouvá buffer stream             */
/* ========================================================================= */

uint8_t wd279x_mirror_status_get(st_WD279X *chip)
{
    if (chip && chip->wd1773) return wd1773_status(chip);
    if (chip->status_mode == WD279X_STATUS_MODE_TYPE_I)
    {
        /* build_type1_status() je side-effect free - čte regSTATUS a
         * drive_is_ready() (= jen flagy mounted/handler_valid/geometry_valid
         * z current_drive()). */
        return build_type1_status(chip);
    }
    /* Type II/III: vrátíme regSTATUS jak je (raw). Pending one-shot bity
     * (pending_busy_status, pending_drq) NEjsou aplikované - mirror ukazuje
     * "klidový" stav bez vyvolání side-effect cesty. */
    return chip->regSTATUS;
}

uint8_t wd279x_mirror_track_get(st_WD279X *chip)
{
    return chip->regTRACK;
}

uint8_t wd279x_mirror_sector_get(st_WD279X *chip)
{
    return chip->regSECTOR;
}


/* ========================================================================= */
/* Public API - dekódování command opcode (debugger / hwlog detail).         */
/*                                                                           */
/* Funkce nejsou závislé na žádném chip state (čisté lookup). Volajícím      */
/* je hwlog detail decoder (eventlog_decoder.c) a FDC State debugger okno.   */
/* ========================================================================= */

en_WD279X_COMMAND_TYPE wd279x_decode_command_type(uint8_t cmd)
{
    /* Type IV Force Interrupt má dedikovaný 0xDX rozsah - umístit ho
     * dřív než generický 0xC..0xF rozhodovací strom by stejně fungovalo,
     * ale switch nad top nibble je přehlednější. */
    uint8_t top = (uint8_t)(cmd >> 4);
    switch (top)
    {
    case 0x0: return WD279X_CMD_RESTORE;
    case 0x1: return WD279X_CMD_SEEK;
    case 0x2:
    case 0x3:
        /* Step: bit 4 (= 0x10) rozhoduje update Track registr. */
        return (cmd & 0x10) ? WD279X_CMD_STEP_UPDATE : WD279X_CMD_STEP;
    case 0x4:
    case 0x5:
        return (cmd & 0x10) ? WD279X_CMD_STEP_IN_UPDATE : WD279X_CMD_STEP_IN;
    case 0x6:
    case 0x7:
        return (cmd & 0x10) ? WD279X_CMD_STEP_OUT_UPDATE : WD279X_CMD_STEP_OUT;
    case 0x8:
    case 0x9:
        /* Read Sector single/multi (bit 4) - typ je společný. */
        return WD279X_CMD_READ_SECTOR;
    case 0xA:
    case 0xB:
        return WD279X_CMD_WRITE_SECTOR;
    case 0xC: return WD279X_CMD_READ_ADDRESS;
    case 0xD: return WD279X_CMD_FORCE_INTERRUPT;
    case 0xE: return WD279X_CMD_READ_TRACK;
    case 0xF: return WD279X_CMD_WRITE_TRACK;
    default:  return WD279X_CMD_UNKNOWN;
    }
}


const char *wd279x_command_type_name(en_WD279X_COMMAND_TYPE t)
{
    switch (t)
    {
    case WD279X_CMD_RESTORE:         return "Restore";
    case WD279X_CMD_SEEK:             return "Seek";
    case WD279X_CMD_STEP:             return "Step";
    case WD279X_CMD_STEP_UPDATE:      return "Step+U";
    case WD279X_CMD_STEP_IN:          return "Step In";
    case WD279X_CMD_STEP_IN_UPDATE:   return "Step In+U";
    case WD279X_CMD_STEP_OUT:         return "Step Out";
    case WD279X_CMD_STEP_OUT_UPDATE:  return "Step Out+U";
    case WD279X_CMD_READ_SECTOR:      return "Read Sector";
    case WD279X_CMD_WRITE_SECTOR:     return "Write Sector";
    case WD279X_CMD_READ_ADDRESS:     return "Read Address";
    case WD279X_CMD_READ_TRACK:       return "Read Track";
    case WD279X_CMD_WRITE_TRACK:      return "Write Track";
    case WD279X_CMD_FORCE_INTERRUPT:  return "Force INT";
    case WD279X_CMD_UNKNOWN:
    default:                          return "Unknown";
    }
}
