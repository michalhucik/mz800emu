/* Drive selection and shared sector-image operations. */
#include "wd279x_internal.h"
#include "fdc.h"
#include "libs/dsk/dsk_tools.h"
#include "media_writes.h"

#include <stdlib.h>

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

/* Walk the DSK descriptor order, starting just after the previous field. */
uint8_t next_id_field_index(const st_WD279X *chip, const st_DSK_TRACK_HEADER_INFO *info)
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

bool fdc_write_sector(struct st_FDDrive *drive, uint8_t slot, uint8_t sector, uint8_t *data)
{
    if (!drive || drive->readonly || slot == 0xff ||
        dsk_rw_sector(&drive->handler, DSK_RWOP_WRITE, NULL, NULL, slot, sector, data) != EXIT_SUCCESS)
        return false;
    MEDIA_WRITES_NOTE();
    return true;
}
