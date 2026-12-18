/**
 * @file memext_file.c
 * @brief Soubory dialogů Load MemExt a Save MemExt - implementace (viz memext_file.h)
 *
 * Cesty v UTF-8 otevírá g_fopen(): na Windows přes širokoznakové API,
 * tedy i s diakritikou v cestě a nezávisle na locale CRT. Jméno v hlavičce
 * MZF převádí do Sharp MZ ASCII knihovna mzf (mzf_tools_set_fname()).
 */

#include "memext_file.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>

#include "libs/mzf/mzf.h"
#include "libs/mzf/mzf_tools.h"

/* Invariant hlavičky MZF: 128 bajtů bez výplně, pole na offsetech formátu MZF
 * (mz800-knowledge public/reference/agent/formats/mzf.md). */
G_STATIC_ASSERT(sizeof(st_MEMEXT_MZF_HEADER) == MEMEXT_FILE_MZF_HEADER_SIZE);
G_STATIC_ASSERT(offsetof(st_MEMEXT_MZF_HEADER, type) == 0x00);
G_STATIC_ASSERT(offsetof(st_MEMEXT_MZF_HEADER, filename) == 0x01);
G_STATIC_ASSERT(offsetof(st_MEMEXT_MZF_HEADER, filename_end) == 0x11);
G_STATIC_ASSERT(offsetof(st_MEMEXT_MZF_HEADER, size) == 0x12);
G_STATIC_ASSERT(offsetof(st_MEMEXT_MZF_HEADER, start_addr) == 0x14);
G_STATIC_ASSERT(offsetof(st_MEMEXT_MZF_HEADER, exec_addr) == 0x16);
G_STATIC_ASSERT(offsetof(st_MEMEXT_MZF_HEADER, comment) == 0x18);


G_STATIC_ASSERT(MEMEXT_FILE_MZF_NAME_LEN == MZF_FILE_NAME_LENGTH);
G_STATIC_ASSERT(MEMEXT_FILE_MZF_NAME_END == MZF_FNAME_TERMINATOR);


/**
 * @brief Jméno z pole dialogu (UTF-8) jako ASCII pro mzf_tools_set_fname(): jeden bajt na znak.
 *
 * Bajty pod 80h se převezmou, každý znak mimo ASCII (úvodní bajt sekvence
 * UTF-8, i neplatný) dá jednu mezeru (stejně jako znak bez obrazu v Sharp
 * MZ ASCII u sharpmz_cnv_to()), pokračovací bajty 80h až BFh se vynechají.
 * Výsledek má nejvýš MEMEXT_FILE_MZF_NAME_LEN znaků.
 *
 * @param name     Jméno, řetězec ukončený nulou (nesmí být NULL).
 * @param[out] out Buffer nejméně MEMEXT_FILE_MZF_NAME_LEN + 1 bajtů; vždy ukončený nulou.
 */
static void memext_file_name_to_ascii(const char *name, char *out)
{
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *) name; *p && n < MEMEXT_FILE_MZF_NAME_LEN; p++) {
        if (*p < 0x80) out[n++] = (char) *p;
        else if ((*p & 0xC0) != 0x80) out[n++] = ' ';
    }
    out[n] = '\0';
}


void memext_file_mzf_header_init(st_MEMEXT_MZF_HEADER *hdr, uint8_t type, const char *name, uint32_t size,
                                 uint16_t start, uint16_t exec, const char *comment)
{
    memset(hdr, 0, sizeof(*hdr));
    hdr->type = type;
    /* Jméno do Sharp MZ ASCII stejnou funkcí knihovny mzf, jakou ho čte
     * zpět mzf_tools_get_fname() (kazeta, přímé spuštění MZF). */
    char ascii[MEMEXT_FILE_MZF_NAME_LEN + 1];
    memext_file_name_to_ascii(name ? name : "", ascii);
    st_MZF_HEADER mzf;
    memset(&mzf, 0, sizeof(mzf));
    mzf_tools_set_fname(&mzf, ascii);
    memcpy(hdr->filename, mzf.fname.name, sizeof(hdr->filename));
    hdr->filename_end = mzf.fname.terminator;    hdr->size = (uint16_t) (size & 0xFFFFu);
    hdr->start_addr = start;
    hdr->exec_addr = exec;
    if (comment) {
        const size_t n = strnlen(comment, MEMEXT_FILE_MZF_COMMENT_LEN);
        memcpy(hdr->comment, comment, n);
    }
}


bool memext_file_probe(const char *path, long *end)
{
    if (end) *end = -1;
    if (!path) return false;
    FILE *fp = g_fopen(path, "rb");
    if (!fp) return false;
    if (end && fseek(fp, 0, SEEK_END) == 0) *end = ftell(fp);
    fclose(fp);
    return true;
}


en_MEMEXT_FILE_SAVE memext_file_save(const char *path, const st_MEMEXT_MZF_HEADER *hdr, const uint8_t *data, uint32_t size,
                                     uint32_t *written)
{
    if (written) *written = 0;
    FILE *fp = path ? g_fopen(path, "wb") : NULL;
    if (!fp) return MEMEXT_FILE_SAVE_OPEN_FAILED;
    bool ok = !hdr || fwrite(hdr, 1, MEMEXT_FILE_MZF_HEADER_SIZE, fp) == MEMEXT_FILE_MZF_HEADER_SIZE;
    const size_t w = fwrite(data, 1, size, fp);
    if (fclose(fp) != 0) ok = false; /* data z vyrovnávací paměti CRT jdou na disk až tady */
    if (written) *written = (uint32_t)w;
    if (w != size) return MEMEXT_FILE_SAVE_SHORT_WRITE;
    return ok ? MEMEXT_FILE_SAVE_OK : MEMEXT_FILE_SAVE_IO_ERROR;
}
