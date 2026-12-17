/**
 * @file mediafile_writer.c
 * @brief Jeden zapisovatel na jeden fyzický soubor média (kontrakt v mediafile_writer.h).
 *
 * License: GPLv3.
 */

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "mzarch/mzarch_config.h"
#include "mediafile_writer.h"

#if CFG_HWEXT_HAVE_RAMDISK
#include "../ramdisk/ramdisk.h"
#endif
#if CFG_HWEXT_HAVE_QDISK
#include "../qdisk/qdisk.h"
#endif
#if CFG_HWEXT_HAVE_FDC
#include "../fdc/fdc.h"
#endif
#if CFG_HWEXT_HAVE_GIDE
#include "../gide/gide.h"
#endif
#if CFG_HWEXT_HAVE_IDE8
#include "../ide8/ide8.h"
#endif


const char *mediafile_writer_find(const st_FDC_FILEID *id, en_MEDIAFILE_SUBSYS self)
{
    const char *who = NULL;
    if (!id || !id->path_key) return NULL;
#if CFG_HWEXT_HAVE_RAMDISK
    if (self != MEDIAFILE_SUBSYS_RAMDISK && (who = ramdisk_file_writer(id)) != NULL) return who;
#endif
#if CFG_HWEXT_HAVE_QDISK
    if (self != MEDIAFILE_SUBSYS_QDISK && (who = qdisk_file_writer(id)) != NULL) return who;
#endif
#if CFG_HWEXT_HAVE_FDC
    if (self != MEDIAFILE_SUBSYS_FDC && (who = fdc_file_writer(id)) != NULL) return who;
#endif
#if CFG_HWEXT_HAVE_GIDE
    if (self != MEDIAFILE_SUBSYS_GIDE && (who = gide_file_writer(id)) != NULL) return who;
#endif
#if CFG_HWEXT_HAVE_IDE8
    if (self != MEDIAFILE_SUBSYS_IDE8 && (who = ide8_file_writer(id)) != NULL) return who;
#endif
    (void) self;
    return who;
}


int mediafile_reload_memory_copy(uint8_t *ptr, size_t size, const char *path)
{
    if (!ptr || !size || !path || !path[0]) return -1;
    FILE *fp = g_fopen(path, "rb");
    if (!fp) return -1;
    uint8_t *buf = g_malloc(size + 1);
    /* o bajt víc: delší soubor se pozná bez zjišťování velikosti */
    size_t got = fread(buf, 1, size + 1, fp);
    int err = ferror(fp);
    if (fclose(fp) != 0) err = 1;
    if (err || got != size) {
        g_free(buf);
        return -1;
    }
    memcpy(ptr, buf, size);
    g_free(buf);
    return 0;
}
