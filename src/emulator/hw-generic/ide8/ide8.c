/*
 * File:   ide8.c
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 13. července 2018, 20:36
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
 * @file ide8.c
 * @brief Emulace rozhraní IDE8 a obrazů jeho disků (master, slave).
 *
 * Obrazy disků otevírá ide8_drive_open_image() (z INI, z GUI, z MCP).
 * Dočasný soubor, který vytvořil emulátor sám, otevírá
 * ide8_drive_open_temp_image() a ide8_drive_close_image() ho po zavření
 * smaže. Volá ji MCP `media_insert` s `bytes_b64` (debugger/dbgapi.c,
 * st_DBGAPI_MEDIA_PARAM::filepath_is_temp); dispatch pak soubor nemaže
 * (out_temp_taken).
 */

// http://www.elektronika.kvalitne.cz/ATMEL/necoteorie/IDEtesty/rizeni_CF_HDD.html

/*
 *
 * Podporovane funkce:
 *
 *  RESET
 *  SECTOR_READ
 *  SECTOR_WRITE
 *  SET_FEATURES
 *      - busmode 16 / 8
 *
 *  Podle toho jak se chova NIPOS a ZA-emulator to vypada, ze zapis do registru
 *  nerozlisuje to, zda byl drive vybran, ci nikoliv.
 *  Nyni jsou tedy pri zapisu vsechny registry spolecne a selection se zohlednuje
 *  jen pri zapisu do COMMAND a pro adddressing CHS/LBA (regHEAD).
 *
 *  NIPOS - https://www.ordoz.com/mz800emu/files/nipos/
 */

#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>
#include <glib.h>
#include <glib/gstdio.h>

#include "cfgmain.h"
#include "ide8.h"
#include "baseui/baseui.h"
#include "media_writes.h"
#include "device_request.h"
#include "i18n.h"
#include "snapshot/snapshot_config.h"
#include "../mediafile/mediafile_writer.h"

st_IDE8 g_ide8;

/**
 * @brief Nastaví 64bitovou pozici v souboru obrazu.
 * @param fp     Soubor.
 * @param pos    Pozice v bajtech.
 * @param whence SEEK_SET nebo SEEK_END.
 * @return 0 = v pořádku.
 */
static int image_seek(FILE *fp, int64_t pos, int whence)
{
#ifdef _WIN32
    return _fseeki64(fp, pos, whence);
#else
    return fseeko(fp, (off_t)pos, whence);
#endif
}

/**
 * @brief Délka otevřeného obrazu.
 * @param fp Soubor (pozice se změní).
 * @return Bajty, -1 = chyba.
 */
static int64_t image_length(FILE *fp)
{
    if (image_seek(fp, 0, SEEK_END) != 0) return -1;
#ifdef _WIN32
    return _ftelli64(fp);
#else
    return (int64_t)ftello(fp);
#endif
}

/**
 * @brief Přečte sektor obrazu; co v souboru není (za koncem), jsou nuly.
 * @param drive Disk s otevřeným obrazem.
 * @param block Číslo sektoru od 0.
 * @param buf   Cíl, IDE8_SECTOR_SIZE bajtů.
 * @return EXIT_SUCCESS nebo EXIT_FAILURE (chyba posunu nebo čtení).
 * @post Soubor se nemění.
 */
static int image_read_sector(st_IDE8_DRIVE *drive, uint32_t block, uint8_t *buf)
{
    memset(buf, 0x00, IDE8_SECTOR_SIZE);
    if (image_seek(drive->fp, (int64_t)block * IDE8_SECTOR_SIZE, SEEK_SET) != 0) return EXIT_FAILURE;
    clearerr(drive->fp);
    (void)!fread(buf, 1, IDE8_SECTOR_SIZE, drive->fp);
    return ferror(drive->fp) ? EXIT_FAILURE : EXIT_SUCCESS;
}

/**
 * @brief Zapíše sektor obrazu; obraz podle potřeby zvětší.
 *
 * Mezera mezi dosavadním koncem souboru a zapisovaným sektorem se vyplní
 * nulami. Při jakékoli chybě se už nic dalšího nepíše.
 *
 * @param drive Disk s otevřeným obrazem.
 * @param block Číslo sektoru od 0 (povolené, viz block_is_allowed()).
 * @param buf   Data, IDE8_SECTOR_SIZE bajtů.
 * @return EXIT_SUCCESS nebo EXIT_FAILURE (chyba posunu nebo zápisu).
 * @post Při úspěchu total_blocks zahrnuje sektor @p block.
 */
static int image_write_sector(st_IDE8_DRIVE *drive, uint32_t block, const uint8_t *buf)
{
    const int64_t offset = (int64_t)block * IDE8_SECTOR_SIZE;
    if (block >= drive->total_blocks)
    {
        static const uint8_t zeros[64 * 1024];
        int64_t end = image_length(drive->fp);
        if (end < 0) return EXIT_FAILURE;
        while (end < offset)
        {
            const size_t len = (size_t)MIN(offset - end, (int64_t)sizeof(zeros));
            if (fwrite(zeros, 1, len, drive->fp) != len) return EXIT_FAILURE;
            end += (int64_t)len;
        };
    };
    if (image_seek(drive->fp, offset, SEEK_SET) != 0) return EXIT_FAILURE;
    if (fwrite(buf, 1, IDE8_SECTOR_SIZE, drive->fp) != IDE8_SECTOR_SIZE) return EXIT_FAILURE;
    if (fflush(drive->fp) != 0) return EXIT_FAILURE;
    if (block >= drive->total_blocks) drive->total_blocks = block + 1;
    return EXIT_SUCCESS;
}

/* Doxygen viz ide8.h. */
void ide8_drive_close_image(st_IDE8_DRIVE *drive)
{
    if (drive->fp)
    {
        if (fclose(drive->fp) != 0)
        {
            fprintf(stderr, "%s():%d - Can't write the rest of image '%s'\n", __func__, __LINE__, drive->image_path);
        };
        drive->fp = NULL;
    };
    drive->connected = IDE8_STATE_DISCONNECTED;
    /* Rozdělaný přenos patřil tomuto obrazu; do příštího se nedokončí. */
    drive->cmd = IDE8_CMD_NONE;
    drive->status &= (uint8_t)~IDE8_STS_DRQ;
    /* Dočasný soubor, který vytvořil emulátor (ide8_drive_open_temp_image()),
     * smazat až po zavření (na Windows otevřený soubor smazat nejde). Jiný
     * obraz se nemaže nikdy. */
    if (drive->image_is_temp && drive->image_path)
    {
        if (0 != g_unlink(drive->image_path))
        {
            fprintf(stderr, "%s():%d - Can't delete temporary image '%s'\n", __func__, __LINE__, drive->image_path);
        };
    };
    drive->image_is_temp = 0;
    g_free(drive->image_path);
    drive->image_path = NULL;
    drive->readonly = 0;
    drive->replay_protect = 0;
    drive->in_use = 0;
    fdc_fileid_clear(&drive->id);
}

/* Doxygen viz ide8.h. */
bool ide8_drive_is_readonly(const st_IDE8_DRIVE *drive)
{
    return drive->readonly || drive->replay_protect;
}

/* Doxygen viz ide8.h. */
void ide8_drive_set_replay_protect(st_IDE8_DRIVE *drive, bool on)
{
    drive->replay_protect = (on && drive->fp) ? 1 : 0;
    ide8_drive_check_transfer(drive);
}

/* Doxygen viz ide8.h. */
void ide8_exit(void)
{
    const bool took_lock = !device_state_lock_held();
    if (took_lock) device_state_lock();
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++)
    {
        ide8_drive_close_image(&g_ide8.drive[i]);
        g_free(g_ide8.drive[i].filepath);
        g_ide8.drive[i].filepath = NULL;
    };
    if (took_lock) device_state_unlock();
}

/** @brief Uvede disk do stavu po resetu; rozdělaný přenos zruší, obraz zůstane otevřený. */
static void ide8_drive_reset(st_IDE8_DRIVE *drive)
{
    drive->cmd = IDE8_CMD_NONE;
    if (drive->connected)
    {
        drive->status = IDE8_STS_READY | IDE8_STS_SEEKOK;
        drive->addressing = IDE8_ADDRESSING_CHS;
        drive->busmode = IDE8_BUSMODE_16;
    }
    else
    {
        drive->status = IDE8_STS_BUSY;
    };
}

void ide8_reset(void)
{
    int i;
    for (i = 0; i < IDE8_DRIVES_COUNT; i++)
    {
        ide8_drive_reset(&g_ide8.drive[i]);
    };
    g_ide8.selected = IDE8_DRIVE_MASTER;
    g_ide8.regSECTOR_COUNT = 1;
    g_ide8.regSECTOR = 1;
    g_ide8.regCYLINDER = 0;
    g_ide8.regHEAD = 0;
    g_ide8.regFEATURES = IDE8_FEATURE_8BITOFF; // jen berlicka
    return;
}

/**
 * Na 0. bloku si NIPOS ulozi geometrii (busmode je v 16 bitovem rezimu):
 *
 * 'M', 0, 'Z', 0, cc, 0, cc, 0, hh, 0, 0, 0, ss, 0, 0, 0
 *
 */
static inline int ide8_check_nipos_geometry(st_IDE8_DRIVE *drive, uint8_t *buff)
{

    uint8_t zeros = buff[1] | buff[3] | buff[5] | buff[7];
    zeros |= buff[9] | buff[10] | buff[11];
    zeros |= buff[13] | buff[14] | buff[15];

    if ((buff[0] == 'M') && (buff[2] == 'Z') && (zeros == 0x00))
    {
        uint16_t c = buff[4] | (buff[6] << 8);
        uint8_t h = buff[8];
        uint8_t s = buff[12];

        if ((c) && (h) && (s) && (h <= 0x10))
        {
            drive->geo_c = c;
            drive->geo_h = h;
            drive->geo_s = s;
            return EXIT_SUCCESS;
        };
    };
    return EXIT_FAILURE;
}

const char *ide8_file_writer(const st_FDC_FILEID *id)
{
    for (int i = 0; i < IDE8_DRIVES_COUNT; i++)
    {
        const st_IDE8_DRIVE *drive = &g_ide8.drive[i];
        if (drive->fp && !drive->readonly && fdc_fileid_same(&drive->id, id)) return "IDE8 hard disk";
    };
    return NULL;
}

/** @brief Zavře soubor po neúspěšném otevření obrazu; disk zůstane bez obrazu. */
static int open_image_failed(st_IDE8_DRIVE *drive)
{
    fclose(drive->fp);
    drive->fp = NULL;
    drive->readonly = 0;
    drive->in_use = 0;
    fdc_fileid_clear(&drive->id);
    return EXIT_FAILURE;
}

/* Doxygen viz ide8.h. */
int ide8_drive_open_image_ex(st_IDE8_DRIVE *drive, const char *filepath, unsigned flags)
{
    ide8_drive_close_image(drive);

    /* Relativní filepath resolveme proti cfg_dir (typicky default
     * "hdd0-{mzarch}.img" nebo "hdd1-{mzarch}.img"). Absolutní cesty
     * (z file dialogu) pass through beze změny. */
    char *resolved = sdlapp_paths_resolve_cfg(g_sdlapp->paths, filepath);

    g_print("IDE8 HDD%d - Open image '%s'\n", drive->drive_id, resolved);

    fdc_fileid_init(&drive->id, resolved);
    const char *who = NULL;
    if (!(flags & IDE8_OPEN_READONLY))
    {
        who = mediafile_writer_find(&drive->id, MEDIAFILE_SUBSYS_IDE8);
        if (!who && ide8_file_writer(&drive->id)) who = "the other IDE8 disk";
    };
    if (g_file_test(resolved, G_FILE_TEST_IS_DIR))
    {
        /* Linux otevře ke čtení i adresář; fp zůstane NULL */
    }
    else if (g_file_test(resolved, G_FILE_TEST_EXISTS))
    {
        if (!(flags & IDE8_OPEN_READONLY) && !who) drive->fp = g_fopen(resolved, "r+b");
        if (!drive->fp)
        {
            drive->readonly = 1;
            drive->in_use = who ? 1 : 0;
            drive->fp = g_fopen(resolved, "rb");
        };
    }
    else if ((flags & IDE8_OPEN_CREATE) && !who)
    {
        drive->fp = g_fopen(resolved, "w+b");
        fdc_fileid_refresh(&drive->id);
    };
    if (!drive->fp)
    {
        fprintf(stderr, "%s():%d - Can't open file '%s'\n", __func__, __LINE__, resolved);
        g_free(resolved);
        drive->readonly = 0;
        drive->in_use = 0;
        fdc_fileid_clear(&drive->id);
        return EXIT_FAILURE;
    };
    if (who) fprintf(stderr, "IDE8 HDD%d - image '%s' is written by %s, opened read-only\n", drive->drive_id, resolved, who);
    g_free(resolved);
    /* Bez bufferu v procesu: zápis sektoru předá data rovnou systému. */
    setvbuf(drive->fp, NULL, _IONBF, 0);
    const int64_t length = image_length(drive->fp);
    if (length < 0)
    {
        fprintf(stderr, "%s():%d - Can't get the image size\n", __func__, __LINE__);
        return open_image_failed(drive);
    };
    drive->total_blocks = (uint32_t)MIN(length / IDE8_SECTOR_SIZE, (int64_t)UINT32_MAX);
    g_print("IDE8 HDD%d - total blocks assigned in image: %u\n", drive->drive_id, drive->total_blocks);

    int nipos_geo_found = EXIT_FAILURE;
    if (drive->total_blocks)
    {
        if (EXIT_SUCCESS != image_read_sector(drive, 0, drive->cache))
        {
            fprintf(stderr, "%s():%d - Read error in sector 0\n", __func__, __LINE__);
            return open_image_failed(drive);
        };
        nipos_geo_found = ide8_check_nipos_geometry(drive, drive->cache);
    };

    if (nipos_geo_found == EXIT_SUCCESS)
    {
        g_print("\tNIPOS HDD geometry found\n");
    }
    else
    {
        drive->geo_c = IDE8_DEFAULT_NIPOS_GEO_C;
        drive->geo_h = IDE8_DEFAULT_NIPOS_GEO_H;
        drive->geo_s = IDE8_DEFAULT_NIPOS_GEO_S;
        g_print("\tNIPOS HDD geometry NOT found, use default\n");
    };
    g_print("\tc: %d, h: %d, s: %d = blocks: %d\n", drive->geo_c, drive->geo_h, drive->geo_s, (drive->geo_c * drive->geo_h * drive->geo_s));

    drive->connected = IDE8_STATE_CONNECTED;
    /* cesta otevřeného obrazu pro media_state (MCP); filepath = INI se tu
     * nemění (mění ho volající: ide8_drive_insert_image(), výběr v GUI) */
    drive->image_path = g_strdup(filepath);
    return EXIT_SUCCESS;
}

/* Doxygen viz ide8.h. */
int ide8_drive_open_image(st_IDE8_DRIVE *drive, const char *filepath)
{
    return ide8_drive_open_image_ex(drive, filepath, IDE8_OPEN_CREATE);
}

/** @brief Klíč připojení disku v sekci INI [IDE8]. */
static const char *connected_key(const st_IDE8_DRIVE *drive)
{
    return (drive->drive_id == IDE8_DRIVE_MASTER) ? "hdd0_connected" : "hdd1_connected";
}

/* Doxygen viz ide8.h. */
int ide8_drive_reopen_image(st_IDE8_DRIVE *drive, unsigned flags)
{
    if (EXIT_SUCCESS == ide8_drive_open_image_ex(drive, drive->filepath, flags & ~(unsigned)IDE8_OPEN_CREATE)) return EXIT_SUCCESS;

    char *resolved = sdlapp_paths_resolve_cfg(g_sdlapp->paths, drive->filepath);
    baseui_show_message_tr(1, g_file_test(resolved, G_FILE_TEST_EXISTS)
                                  ? N_("IDE8 HDD%d: the disk image '%s' cannot be opened. The disk stays disconnected.")
                                  : N_("IDE8 HDD%d: the disk image '%s' does not exist. The disk stays disconnected; "
                                       "connect it in HW & Devices > IDE8 to create a new empty image."),
                           drive->drive_id, resolved);
    g_free(resolved);
    snapshot_config_pin_ini_value("IDE8", connected_key(drive), 1);
    return EXIT_FAILURE;
}

/* Doxygen viz ide8.h. */
void ide8_drive_eject_image(st_IDE8_DRIVE *drive)
{
    snapshot_config_unpin("IDE8", connected_key(drive));
    ide8_drive_close_image(drive);
}

int ide8_drive_insert_image(st_IDE8_DRIVE *drive, const char *filepath)
{
    char *path = g_strdup(filepath);
    if (EXIT_SUCCESS != ide8_drive_open_image(drive, path))
    {
        g_free(path);
        return EXIT_FAILURE;
    };
    snapshot_config_unpin("IDE8", connected_key(drive));
    /* `filepath` alokuje cfgfile (malloc)
     * nebo vložení obrazu (g_malloc); g_free() uvolní obojí (GLib >= 2.46
     * používá systémový alokátor). */
    g_free(drive->filepath);
    drive->filepath = path;
    return EXIT_SUCCESS;
}

/* Doxygen viz ide8.h. */
int ide8_drive_open_temp_image(st_IDE8_DRIVE *drive, const char *filepath)
{
    char *path = g_strdup(filepath);
    int ret = ide8_drive_open_image(drive, path);
    g_free(path);
    if (EXIT_SUCCESS != ret)
        return EXIT_FAILURE;
    drive->image_is_temp = 1;
    return EXIT_SUCCESS;
}

int64_t ide8_drive_image_size(en_IDE8_DRIVE drive_id)
{
    if (drive_id >= IDE8_DRIVES_COUNT)
        return 0;
    st_IDE8_DRIVE *drive = &g_ide8.drive[drive_id];
    if (!drive->connected || !drive->fp)
        return 0;
    return image_length(drive->fp);
}

int ide8_drive_read_image(en_IDE8_DRIVE drive_id, ide8_image_chunk_cb cb, void *user)
{
    const int64_t size = ide8_drive_image_size(drive_id);
    if (!cb || size <= 0)
        return EXIT_FAILURE;
    const uint64_t len = (uint64_t)size;
    st_IDE8_DRIVE *drive = &g_ide8.drive[drive_id];
    enum { CHUNK = 256 * 1024 };
    uint8_t *buf = g_malloc(CHUNK);
    int ret = (image_seek(drive->fp, 0, SEEK_SET) == 0) ? EXIT_SUCCESS : EXIT_FAILURE;
    for (uint64_t pos = 0; ret == EXIT_SUCCESS && pos < len;)
    {
        const size_t want = (len - pos > CHUNK) ? CHUNK : (size_t)(len - pos);
        if (fread(buf, 1, want, drive->fp) != want)
        {
            ret = EXIT_FAILURE;
            break;
        }
        cb(buf, want, user);
        pos += want;
    }
    g_free(buf);
    return ret;
}

void ide8_init(void)
{
    /* při startu už běží okna, cesty a obrazy proto měnit jen pod zámkem */
    const bool took_lock = !device_state_lock_held();
    if (took_lock) device_state_lock();

    int i;
    for (i = 0; i < IDE8_DRIVES_COUNT; i++)
    {
        st_IDE8_DRIVE *drive = &g_ide8.drive[i];
        drive->drive_id = i;
        drive->connected = IDE8_STATE_DISCONNECTED;
        drive->filepath = g_new0(char, 1);
    };
    g_ide8.selected = IDE8_DRIVE_MASTER;

    CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, "IDE8");
    CFGELM *elm;

    CFGELM *elm_conn_hdd0 = cfgmodule_register_new_element(cmod, "hdd0_connected", CFGENTYPE_BOOL, IDE8_STATE_DISCONNECTED);
    cfgelement_set_handlers(elm_conn_hdd0, NULL, (void *)&g_ide8.drive[IDE8_DRIVE_MASTER].connected);

    elm = cfgmodule_register_new_element(cmod, "hdd0_filepath", CFGENTYPE_TEXT, IDE8_DEFAULT_FILEPATH_DRIVE0);
    cfgelement_set_pointers(elm, (void *)&g_ide8.drive[IDE8_DRIVE_MASTER].filepath, (void *)&g_ide8.drive[IDE8_DRIVE_MASTER].filepath);

    CFGELM *elm_conn_hdd1 = cfgmodule_register_new_element(cmod, "hdd1_connected", CFGENTYPE_BOOL, IDE8_STATE_DISCONNECTED);
    cfgelement_set_handlers(elm_conn_hdd1, NULL, (void *)&g_ide8.drive[IDE8_DRIVE_SLAVE].connected);

    elm = cfgmodule_register_new_element(cmod, "hdd1_filepath", CFGENTYPE_TEXT, IDE8_DEFAULT_FILEPATH_DRIVE1);
    cfgelement_set_pointers(elm, (void *)&g_ide8.drive[IDE8_DRIVE_SLAVE].filepath, (void *)&g_ide8.drive[IDE8_DRIVE_SLAVE].filepath);

    cfgmodule_parse(cmod);
    cfgmodule_propagate(cmod);

    if (cfgelement_get_bool_value(elm_conn_hdd0))
    {
        ide8_drive_reopen_image(&g_ide8.drive[IDE8_DRIVE_MASTER], 0);
    };

    if (cfgelement_get_bool_value(elm_conn_hdd1))
    {
        ide8_drive_reopen_image(&g_ide8.drive[IDE8_DRIVE_SLAVE], 0);
    };

    ide8_reset();
    if (took_lock) device_state_unlock();
}

/* Doxygen viz ide8.h. */
void ide8_drive_set_connected(en_IDE8_DRIVE drive_id, en_IDE8_STATE connected)
{
    st_IDE8_DRIVE *drive = &g_ide8.drive[drive_id];
    if (connected == IDE8_STATE_CONNECTED && connected != drive->connected)
    {
        /* Po neúspěchu zůstane připnutá volba z INI (obraz na odpojené jednotce). */
        if (ide8_drive_open_image(drive, drive->filepath) != EXIT_SUCCESS) return;
    };
    snapshot_config_unpin("IDE8", connected_key(drive));
    if (connected == IDE8_STATE_DISCONNECTED && connected != drive->connected)
    {
        ide8_drive_close_image(drive);
        g_print("IDE8 HDD%d - Disconnected\n", drive_id);
    };
}

/**
 * @brief Smí program na sektor?
 *
 * Uvnitř obrazu vždy (obraz od uživatele může být větší než mez), za jeho
 * koncem jen do IDE8_MAX_IMG_BLOCKS.
 */
static bool block_is_allowed(const st_IDE8_DRIVE *drive, uint32_t block)
{
    return block < drive->total_blocks || block < IDE8_MAX_IMG_BLOCKS;
}

/* Doxygen viz ide8.h. */
void ide8_drive_check_transfer(st_IDE8_DRIVE *drive)
{
    if (drive->cmd != IDE8_CMD_SECTOR_READ && drive->cmd != IDE8_CMD_SECTOR_WRITE) return;
    if (drive->fp && block_is_allowed(drive, drive->block) &&
        (drive->cmd == IDE8_CMD_SECTOR_READ || !ide8_drive_is_readonly(drive))) return;
    drive->cmd = IDE8_CMD_NONE;
    drive->status &= (uint8_t)~IDE8_STS_DRQ;
}

/**
 * @brief Načte sektor drive->block do bufferu a nabídne ho programu.
 * @param drive Disk s otevřeným obrazem.
 * @return EXIT_SUCCESS (DRQ, sector_count o 1 menší); EXIT_FAILURE =
 *         nepovolený sektor (stav READY + ERROR) nebo chyba čtení (ERROR).
 * @post Obraz se nemění, ani když sektor leží za jeho koncem.
 */
static int ide8_drive_sector_read(st_IDE8_DRIVE *drive)
{
    if (!block_is_allowed(drive, drive->block))
    {
        // TODO: nastavit err reg
        drive->status = IDE8_STS_READY | IDE8_STS_ERROR;
        return EXIT_FAILURE;
    };
    if (EXIT_SUCCESS != image_read_sector(drive, drive->block, drive->cache))
    {
        fprintf(stderr, "%s():%d - Read error in sector %u\n", __func__, __LINE__, drive->block);
        // TODO: nastavit err reg
        drive->status = IDE8_STS_ERROR;
        return EXIT_FAILURE;
    };

    drive->status = IDE8_STS_READY | IDE8_STS_DRQ;
    drive->sector_count--;
    drive->data_pos = 0;
    return EXIT_SUCCESS;
}

/**
 * @brief Zapíše buffer do sektoru drive->block; sektor 0 může změnit geometrii (NIPOS).
 * @param drive Disk s otevřeným obrazem.
 * @return EXIT_SUCCESS (sector_count o 1 menší); EXIT_FAILURE = chyba
 *         zápisu (stav WRERROR + ERROR).
 * @pre Sektor je povolený (block_is_allowed()).
 */
static int ide8_drive_sector_write(st_IDE8_DRIVE *drive)
{
    if (EXIT_SUCCESS != image_write_sector(drive, drive->block, drive->cache))
    {
        fprintf(stderr, "%s():%d - Write error in sector %u\n", __func__, __LINE__, drive->block);
        // TODO: nastavit err reg
        drive->status = IDE8_STS_ERROR | IDE8_STS_WRERROR;
        return EXIT_FAILURE;
    };

    if (drive->block == 0)
    {
        uint16_t c = drive->geo_c;
        uint8_t h = drive->geo_h;
        uint8_t s = drive->geo_s;
        if (EXIT_SUCCESS == ide8_check_nipos_geometry(drive, drive->cache))
        {
            if ((c != drive->geo_c) || (h != drive->geo_h) || (s != drive->geo_s))
            {
                g_print("IDE8 HDD%d NIPOS HDD geometry changed:\n", drive->drive_id);
                g_print("c: %d, h: %d, s: %d = blocks: %d\n", drive->geo_c, drive->geo_h, drive->geo_s, (drive->geo_c * drive->geo_h * drive->geo_s));
            };
        };
    };

    drive->sector_count--;
    drive->data_pos = 0;
    return EXIT_SUCCESS;
}

static uint8_t ide8_drive_read_data(st_IDE8_DRIVE *drive)
{
    if (drive->cmd != IDE8_CMD_SECTOR_READ)
        return 0x00;
    uint8_t value = drive->cache[drive->data_pos];
    if (drive->busmode == IDE8_BUSMODE_16)
    {
        drive->data_pos += 2;
    }
    else
    {
        drive->data_pos += 1;
    };
    if (drive->data_pos >= IDE8_SECTOR_SIZE)
    {
        if (drive->sector_count)
        {
            drive->block++;
            if (EXIT_SUCCESS != ide8_drive_sector_read(drive))
            {
                drive->cmd = IDE8_CMD_NONE;
            };
        }
        else
        {
            drive->status = IDE8_STS_READY;
            drive->cmd = IDE8_CMD_NONE;
        };
    };
    return value;
}

uint8_t ide8_read_byte(en_IDE8_ADDR addr)
{
    uint8_t value = 0xff;
    switch (addr)
    {

    case IDE8_ADDR_DATA:
        value = ide8_drive_read_data(&g_ide8.drive[g_ide8.selected]);
        break;

    case IDE8_ADDR_STATUS:
        value = g_ide8.drive[g_ide8.selected].status;
        if (g_ide8.drive[g_ide8.selected].status & IDE8_STS_ERROR)
        {
            g_ide8.drive[g_ide8.selected].status = IDE8_STS_READY;
        };
        break;

    default:
        fprintf(stderr, "%s():%d - Read unsupported addr 0x%02x\n", __func__, __LINE__, addr);
    };

    // g_print ( "read port: 0x%02x - 0x%02x\n", ( 0x78 | addr ), value );
    return value;
}

/**
 * @brief Připraví přenos sektorů podle registrů: adresu a počet.
 *
 * LBA čísluje sektory od 0, CHS od 1. Počet 0 znamená 256 sektorů.
 *
 * @param drive Vybraný disk.
 * @return EXIT_SUCCESS; EXIT_FAILURE = disk je odpojený (stav ERROR) nebo
 *         adresa není povolená (stav READY + ERROR); příkaz pak nezačne.
 */
static int ide8_drive_assign_registers(st_IDE8_DRIVE *drive)
{
    if (!drive->fp)
    {
        drive->status = IDE8_STS_ERROR;
        return EXIT_FAILURE;
    };

    uint32_t block;
    bool valid = true;
    if (drive->addressing == IDE8_ADDRESSING_LBA)
    {
        block = g_ide8.regSECTOR;
        block |= (uint32_t)g_ide8.regCYLINDER << 8;
        block |= (uint32_t)g_ide8.regHEAD << 24;
    }
    else
    {
        valid = (g_ide8.regSECTOR) && (g_ide8.regSECTOR <= drive->geo_s) && (g_ide8.regCYLINDER < drive->geo_c) && (g_ide8.regHEAD < drive->geo_h);
        block = g_ide8.regCYLINDER * drive->geo_h * drive->geo_s;
        block += g_ide8.regHEAD * drive->geo_s;
        block += g_ide8.regSECTOR - 1;
    };
    if (!valid || !block_is_allowed(drive, block))
    {
        // TODO: nastavit err reg
        drive->status = IDE8_STS_READY | IDE8_STS_ERROR;
        return EXIT_FAILURE;
    };
    drive->block = block;
    drive->sector_count = g_ide8.regSECTOR_COUNT ? g_ide8.regSECTOR_COUNT : IDE8_MAX_SECTOR_COUNT;
    return EXIT_SUCCESS;
}

/** @brief Příkaz SECTOR READ: načte první sektor. Vrací jako ide8_drive_assign_registers(). */
static int ide8_drive_cmd_read(st_IDE8_DRIVE *drive)
{
    if (EXIT_SUCCESS != ide8_drive_assign_registers(drive))
        return EXIT_FAILURE;
    return ide8_drive_sector_read(drive);
}

/**
 * @brief Příkaz SECTOR WRITE: vyžádá si data prvního sektoru.
 * @return Jako ide8_drive_assign_registers(); na chráněném disku EXIT_FAILURE
 *         se stavem READY + WRERROR + ERROR.
 */
static int ide8_drive_cmd_write(st_IDE8_DRIVE *drive)
{
    if (EXIT_SUCCESS != ide8_drive_assign_registers(drive))
        return EXIT_FAILURE;
    if (ide8_drive_is_readonly(drive))
    {
        drive->status = IDE8_STS_READY | IDE8_STS_WRERROR | IDE8_STS_ERROR;
        return EXIT_FAILURE;
    };
    drive->data_pos = 0;
    drive->status = IDE8_STS_READY | IDE8_STS_DRQ;
    return EXIT_SUCCESS;
}

static void ide8_drive_cmd_set_features(st_IDE8_DRIVE *drive)
{

    switch (g_ide8.regFEATURES)
    {

    case IDE8_FEATURE_8BITON:
        // g_print ( "set feature - busmode 8\n" );
        drive->busmode = IDE8_BUSMODE_8;
        break;

    case IDE8_FEATURE_8BITOFF:
        // g_print ( "set feature - busmode 16\n" );
        drive->busmode = IDE8_BUSMODE_16;
        break;

    default:
        fprintf(stderr, "%s():%d - Unsupported feature: 0x%02x\n", __func__, __LINE__, g_ide8.regFEATURES);
    };
}

static void ide8_write_command(en_IDE8_CMD cmd)
{
    int ret = EXIT_SUCCESS;
    switch (cmd)
    {

    case IDE8_CMD_RESET:
        // g_print ( "port write command RESET\n" );
        ide8_drive_reset(&g_ide8.drive[g_ide8.selected]);
        break;

    case IDE8_CMD_SECTOR_READ:
        // g_print ( "port write command READ\n" );
        ret = ide8_drive_cmd_read(&g_ide8.drive[g_ide8.selected]);
        break;

    case IDE8_CMD_SECTOR_WRITE:
        // g_print ( "port write command WRITE\n" );
        ret = ide8_drive_cmd_write(&g_ide8.drive[g_ide8.selected]);
        break;

    case IDE8_CMD_SET_FEATURES:
        // g_print ( "port write command SET_FEATURES\n" );
        ide8_drive_cmd_set_features(&g_ide8.drive[g_ide8.selected]);
        break;

    default:
        fprintf(stderr, "%s():%d - Unknown command: 0x%02x\n", __func__, __LINE__, cmd);
        return;
    };
    if (ret == EXIT_SUCCESS)
    {
        g_ide8.drive[g_ide8.selected].cmd = cmd;
    }
    else
    {
        g_ide8.drive[g_ide8.selected].cmd = IDE8_CMD_NONE;
    };
}

static void ide8_drive_write_data(st_IDE8_DRIVE *drive, uint8_t value)
{
    if (drive->cmd != IDE8_CMD_SECTOR_WRITE)
        return;

    drive->cache[drive->data_pos] = value;

    if (drive->busmode == IDE8_BUSMODE_16)
    {
        drive->data_pos += 2;
    }
    else
    {
        drive->data_pos += 1;
    };

    if (drive->data_pos < IDE8_SECTOR_SIZE)
        return;

    /* Zápis na médium (checkpoint záznamu vstupů, media_writes.h). */
    MEDIA_WRITES_NOTE();
    if (EXIT_SUCCESS != ide8_drive_sector_write(drive))
    {
        drive->cmd = IDE8_CMD_NONE;
        return;
    };
    if (!drive->sector_count)
    {
        drive->status = IDE8_STS_READY;
        drive->cmd = IDE8_CMD_NONE;
        return;
    };
    drive->block++;
    if (!block_is_allowed(drive, drive->block))
    {
        /* přenos došel na mez: data dalšího sektoru se už nepřijmou */
        drive->status = IDE8_STS_READY | IDE8_STS_ERROR;
        drive->cmd = IDE8_CMD_NONE;
        return;
    };
    drive->status = IDE8_STS_READY | IDE8_STS_DRQ;
}

void ide8_write_byte(en_IDE8_ADDR addr, uint8_t value)
{

    switch (addr)
    {
    case IDE8_ADDR_DATA:
        ide8_drive_write_data(&g_ide8.drive[g_ide8.selected], value);
        break;

    case IDE8_ADDR_FEATURES:
        // g_print ( "port 0x%02x write feature 0x%02x\n", ( 0x78 | addr ), value );
        g_ide8.regFEATURES = value;
        break;

    case IDE8_ADDR_SCOUNT:
        // g_print ( "port 0x%02x write sector count 0x%02x\n", ( 0x78 | addr ), value );
        g_ide8.regSECTOR_COUNT = value;
        break;

    case IDE8_ADDR_SECTOR:
        // g_print ( "port 0x%02x write sector 0x%02x\n", ( 0x78 | addr ), value );
        g_ide8.regSECTOR = value;
        break;

    case IDE8_ADDR_LCYL:
        // g_print ( "port 0x%02x write Lcyl 0x%02x\n", ( 0x78 | addr ), value );
        g_ide8.regCYLINDER &= 0xff00;
        g_ide8.regCYLINDER |= value;
        break;

    case IDE8_ADDR_HCYL:
        // g_print ( "port 0x%02x write Hcyl 0x%02x\n", ( 0x78 | addr ), value );
        g_ide8.regCYLINDER &= 0x00ff;
        g_ide8.regCYLINDER |= (value << 8);
        break;

    case IDE8_ADDR_HEAD:
        // g_print ( "port 0x%02x write head 0x%02x\n", ( 0x78 | addr ), value );
        g_ide8.regHEAD = value & 0x0f;
        g_ide8.selected = (value & IDE8_HEAD_MSMASK) ? IDE8_DRIVE_SLAVE : IDE8_DRIVE_MASTER;
        g_ide8.drive[g_ide8.selected].addressing = (value & IDE8_HEAD_BUSMODEMASK) ? IDE8_ADDRESSING_LBA : IDE8_ADDRESSING_CHS;
        break;

    case IDE8_ADDR_COMMAND:
        ide8_write_command(value);
        break;

    default:
        fprintf(stderr, "%s():%d - Write to unsupported addr 0x%02x, value: 0x%02x\n", __func__, __LINE__, addr, value);
    };
}
