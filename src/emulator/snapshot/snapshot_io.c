/**
 * @file snapshot_io.c
 * @brief I/O vrstva snapshot systému - implementace nad minizip-ng, hash a surový obraz (checkpoint)
 *
 * Soubor se zapisuje přes vlastní proud (st_FILE_STREAM), ne přes
 * mz_zip_writer_open_file(): minizip-ng (ověřeno ve zdroji 4.0.10 a 4.2.2)
 * při zavření zahodí chybu dopsání posledního bloku a mz_zip_writer_close()
 * vrátí úspěch i na plném disku.
 */

#include "snapshot_io.h"
#include "snapshot_xml.h"

#include <mz.h>
#include <mz_strm.h>
#include <mz_strm_mem.h>
#include <mz_zip.h>
#include <mz_zip_rw.h>

#include <errno.h>
#include <fcntl.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#ifndef O_BINARY
/** @brief Mimo Windows binární režim neexistuje. */
#define O_BINARY 0
#endif


/**
 * @brief Proud minizip-ng nad souborem stdio, který si pamatuje chybu zápisu.
 *
 * @invariant `stream` je první člen (minizip-ng pracuje s mz_stream*).
 *            `failed` se po nastavení nevrací na false.
 */
typedef struct st_FILE_STREAM {
    mz_stream stream;   /**< Rozhraní minizip-ng (s_file_vtbl). */
    FILE *fp;           /**< Dočasný soubor; NULL = zavřený. */
    bool failed;        /**< Některý zápis nebo posun selhal. */
} st_FILE_STREAM;


/* Interní struktura I/O handle */
struct snapshot_io_t {
    void *handle;           /* minizip-ng writer nebo reader */
    bool writing;           /* true = zápis, false = čtení */
    bool is_buffer;         /* true = backed by mem stream, false = file */
    void *mem_stream;       /* mem stream při buffer módu, jinak NULL */
    st_FILE_STREAM *file;   /* zápis do souboru, jinak NULL */
    char *target;           /* cíl zápisu do souboru, jinak NULL */
    char *tmp;              /* dočasný soubor vedle cíle; NULL = není, nebo už cíl nahradil */
    int compression_level;  /* kompresní úroveň (jen pro zápis) */
    /* Pro inkrementální výpočet checksumu při zápisu */
    GPtrArray *written_names;  /* seznam názvů zapsaných entries */
    GPtrArray *written_data;   /* seznam GBytes* s daty entries */
    /* Hashovací režim (snapshot_io_open_hash): entries se nezapisují do ZIP,
     * jen se počítá SHA-256 přes jméno, délku a data; handle je NULL. */
    GChecksum *hash;
    /* Surový zápis (snapshot_io_open_write_raw): rozpracovaný obraz; handle je NULL. */
    st_SNAPSHOT_RAW *raw_w;
    /* Surové čtení (snapshot_io_open_read_raw): čtený obraz (nevlastní); handle je NULL. */
    const st_SNAPSHOT_RAW *raw_r;
};


/* ========================================================================= */
/*                     Surový obraz (checkpoint v paměti)                    */
/* ========================================================================= */

/**
 * @brief Stránka velké položky surového obrazu.
 *
 * @invariant `ref` >= 1, dokud stránku drží aspoň jeden obraz; `acct` (smí
 *            být NULL) obsahuje `len` bajtů této stránky po celou dobu
 *            její existence.
 */
typedef struct st_RAW_PAGE {
    gint ref;           /**< Počet obrazů, které stránku drží. */
    size_t *acct;       /**< Čítač bajtů stránek (vlastník bufferu), NULL = nepočítá se. */
    uint32_t len;       /**< Délka dat (<= SNAPSHOT_RAW_PAGE_SIZE; kratší jen poslední stránka položky). */
    uint8_t data[];     /**< Data. */
} st_RAW_PAGE;

/**
 * @brief Položka surového obrazu.
 *
 * @invariant Stránkovaná položka (`npages` > 0 nebo `size` >= SNAPSHOT_RAW_PAGED_MIN)
 *            má data ve stránkách `first_page .. first_page + npages - 1`,
 *            ostatní v bloku malých položek od `off`.
 */
typedef struct st_RAW_ENTRY {
    char *name;         /**< Jméno položky (g_strdup). */
    size_t size;        /**< Délka dat. */
    size_t off;         /**< Posun v bloku malých položek (nestránkovaná položka). */
    guint first_page;   /**< Index první stránky (stránkovaná položka). */
    guint npages;       /**< Počet stránek (0 = položka v bloku malých položek). */
} st_RAW_ENTRY;

struct st_SNAPSHOT_RAW {
    GArray *entries;        /**< st_RAW_ENTRY v pořadí zápisu. */
    GByteArray *small;      /**< Data malých položek za sebou. */
    GPtrArray *pages;       /**< st_RAW_PAGE* všech stránkovaných položek. */
    size_t *page_bytes;     /**< Čítač bajtů stránek (z snapshot_io_open_write_raw). */
    unsigned new_pages;     /**< Stránky, které při zápisu vznikly (nesdílené). */
};


/** @brief Uvolní jeden odkaz na stránku; poslední odkaz stránku uvolní a sníží čítač. */
static void raw_page_unref(st_RAW_PAGE *p)
{
    if (!p) return;
    if (!g_atomic_int_dec_and_test(&p->ref)) return;
    if (p->acct) *p->acct -= p->len;
    g_free(p);
}


void snapshot_raw_free(st_SNAPSHOT_RAW *raw)
{
    if (!raw) return;
    if (raw->entries) {
        for (guint i = 0; i < raw->entries->len; i++) {
            g_free(g_array_index(raw->entries, st_RAW_ENTRY, i).name);
        }
        g_array_free(raw->entries, TRUE);
    }
    if (raw->small) g_byte_array_free(raw->small, TRUE);
    if (raw->pages) {
        for (guint i = 0; i < raw->pages->len; i++) raw_page_unref(g_ptr_array_index(raw->pages, i));
        g_ptr_array_free(raw->pages, TRUE);
    }
    g_free(raw);
}


size_t snapshot_raw_own_bytes(const st_SNAPSHOT_RAW *raw)
{
    if (!raw) return 0;
    size_t b = sizeof(*raw) + raw->small->len + raw->pages->len * sizeof(gpointer)
               + raw->entries->len * sizeof(st_RAW_ENTRY);
    for (guint i = 0; i < raw->entries->len; i++) {
        b += strlen(g_array_index(raw->entries, st_RAW_ENTRY, i).name) + 1;
    }
    return b;
}


size_t snapshot_raw_logical_bytes(const st_SNAPSHOT_RAW *raw)
{
    if (!raw) return 0;
    size_t b = 0;
    for (guint i = 0; i < raw->entries->len; i++) b += g_array_index(raw->entries, st_RAW_ENTRY, i).size;
    return b;
}


unsigned snapshot_raw_new_pages(const st_SNAPSHOT_RAW *raw)
{
    return raw ? raw->new_pages : 0;
}


/** @brief Najde položku podle jména, NULL = není. */
static const st_RAW_ENTRY *raw_find(const st_SNAPSHOT_RAW *raw, const char *name)
{
    if (!raw) return NULL;
    for (guint i = 0; i < raw->entries->len; i++) {
        const st_RAW_ENTRY *e = &g_array_index(raw->entries, st_RAW_ENTRY, i);
        if (strcmp(e->name, name) == 0) return e;
    }
    return NULL;
}


/**
 * @brief Připojí položku do rozpracovaného obrazu.
 *
 * Velkou položku rozdělí na stránky; stránku shodnou se stránkou téže
 * položky v základu (stejné jméno a délka, stejný čítač) sdílí.
 * Stejné jméno zapsané podruhé přidá další položku; čtení vrátí první
 * (handlery jména neopakují).
 */
static void raw_append(snapshot_io_t *io, const st_SNAPSHOT_RAW *base, const char *name,
                       const uint8_t *data, size_t size)
{
    st_SNAPSHOT_RAW *raw = io->raw_w;
    st_RAW_ENTRY e = { .name = g_strdup(name), .size = size };
    if (size < SNAPSHOT_RAW_PAGED_MIN) {
        e.off = raw->small->len;
        if (size) g_byte_array_append(raw->small, data, (guint)size);
        g_array_append_val(raw->entries, e);
        return;
    }
    const st_RAW_ENTRY *be = NULL;
    if (base && raw->page_bytes && base->page_bytes == raw->page_bytes) {
        be = raw_find(base, name);
        if (be && (be->size != size || !be->npages)) be = NULL;
    }
    e.first_page = raw->pages->len;
    e.npages = (guint)((size + SNAPSHOT_RAW_PAGE_SIZE - 1) / SNAPSHOT_RAW_PAGE_SIZE);
    for (guint p = 0; p < e.npages; p++) {
        size_t off = (size_t)p * SNAPSHOT_RAW_PAGE_SIZE;
        uint32_t len = (uint32_t)MIN((size_t)SNAPSHOT_RAW_PAGE_SIZE, size - off);
        if (be) {
            st_RAW_PAGE *bp = g_ptr_array_index(base->pages, be->first_page + p);
            if (bp->len == len && memcmp(bp->data, data + off, len) == 0) {
                g_atomic_int_inc(&bp->ref);
                g_ptr_array_add(raw->pages, bp);
                continue;
            }
        }
        st_RAW_PAGE *np = g_malloc(sizeof(st_RAW_PAGE) + len);
        np->ref = 1;
        np->acct = raw->page_bytes;
        np->len = len;
        memcpy(np->data, data + off, len);
        if (np->acct) *np->acct += len;
        raw->new_pages++;
        g_ptr_array_add(raw->pages, np);
    }
    g_array_append_val(raw->entries, e);
}


/** @brief Zkopíruje data položky surového obrazu do @p dst (`e->size` bajtů). */
static void raw_copy_out(const st_SNAPSHOT_RAW *raw, const st_RAW_ENTRY *e, uint8_t *dst)
{
    if (!e->npages) {
        if (e->size) memcpy(dst, raw->small->data + e->off, e->size);
        return;
    }
    size_t off = 0;
    for (guint p = 0; p < e->npages; p++) {
        const st_RAW_PAGE *pg = g_ptr_array_index(raw->pages, e->first_page + p);
        memcpy(dst + off, pg->data, pg->len);
        off += pg->len;
    }
}


snapshot_io_t *snapshot_io_open_write_raw(const st_SNAPSHOT_RAW *base, size_t *page_bytes)
{
    snapshot_io_t *io = g_new0(snapshot_io_t, 1);
    io->writing = true;
    st_SNAPSHOT_RAW *raw = g_new0(st_SNAPSHOT_RAW, 1);
    raw->entries = g_array_new(FALSE, FALSE, sizeof(st_RAW_ENTRY));
    raw->small = g_byte_array_sized_new(32 * 1024);
    raw->pages = g_ptr_array_new();
    raw->page_bytes = page_bytes;
    io->raw_w = raw;
    /* základ pro sdílení stránek: ukazatel drží handle jen po dobu zápisu */
    io->raw_r = base;
    return io;
}


en_SNAPSHOT_RESULT snapshot_io_close_to_raw(snapshot_io_t *io, st_SNAPSHOT_RAW **out_raw)
{
    if (out_raw) *out_raw = NULL;
    if (!io || !io->raw_w || !out_raw) {
        snapshot_io_close(io);
        return SNAPSHOT_ERR_IO;
    }
    *out_raw = io->raw_w;
    io->raw_w = NULL;
    g_free(io);
    return SNAPSHOT_OK;
}


snapshot_io_t *snapshot_io_open_read_raw(const st_SNAPSHOT_RAW *raw)
{
    if (!raw) return NULL;
    snapshot_io_t *io = g_new0(snapshot_io_t, 1);
    io->writing = false;
    io->raw_r = raw;
    return io;
}


/* ========================================================================= */
/*                            Pomocné funkce                                 */
/* ========================================================================= */

/**
 * Kontrola bezpečnosti názvu entry (ochrana proti path traversal)
 */
static bool io_validate_entry_name(const char *entry_name)
{
    if (!entry_name || entry_name[0] == '\0') return false;

    /* Žádné absolutní cesty */
    if (entry_name[0] == '/' || entry_name[0] == '\\') return false;

    /* Žádné ".." v cestě */
    if (strstr(entry_name, "..") != NULL) return false;

    /* Žádné zpětné lomítko (Windows cesty) */
    if (strchr(entry_name, '\\') != NULL) return false;

    return true;
}


/* ========================================================================= */
/*                           Otevření / zavření                              */
/* ========================================================================= */

#ifdef MZTEST_HEADLESS
/** @brief [test] Kolik bajtů se vejde na disk; záporné = bez omezení. */
static int64_t s_test_disk_space = -1;

void snapshot_io_test_disk_space(int64_t bytes)
{
    s_test_disk_space = bytes;
}
#endif


/** @brief Je soubor proudu otevřený? @return MZ_OK, nebo MZ_OPEN_ERROR. */
static int32_t file_stream_is_open(void *stream)
{
    return ((st_FILE_STREAM *)stream)->fp ? MZ_OK : MZ_OPEN_ERROR;
}


/** @brief Zapíše @p size bajtů; méně zapsaných nastaví `failed`. @return Počet zapsaných bajtů. */
static int32_t file_stream_write(void *stream, const void *buf, int32_t size)
{
    st_FILE_STREAM *f = stream;
#ifdef MZTEST_HEADLESS
    /* Jako stdio: plný disk se pozná, až když se data nevejdou ani do bufferu. */
    if (s_test_disk_space >= 0 && ftell(f->fp) + size > s_test_disk_space + BUFSIZ) {
        f->failed = true;
        return 0;
    }
#endif
    const size_t done = fwrite(buf, 1, (size_t)size, f->fp);
    if (done != (size_t)size) f->failed = true;
    return (int32_t)done;
}


/** @brief Pozice v souboru. @return Pozice, záporná = chyba. */
static int64_t file_stream_tell(void *stream)
{
#ifdef _WIN32
    return _ftelli64(((st_FILE_STREAM *)stream)->fp);
#else
    return (int64_t)ftello(((st_FILE_STREAM *)stream)->fp);
#endif
}


/** @brief Posun v souboru (MZ_SEEK_SET, MZ_SEEK_CUR, MZ_SEEK_END); chyba nastaví `failed`. @return MZ_OK, nebo MZ_SEEK_ERROR. */
static int32_t file_stream_seek(void *stream, int64_t offset, int32_t origin)
{
    st_FILE_STREAM *f = stream;
    const int whence = (origin == MZ_SEEK_SET) ? SEEK_SET : (origin == MZ_SEEK_CUR) ? SEEK_CUR : SEEK_END;
#ifdef _WIN32
    const int rc = _fseeki64(f->fp, offset, whence);
#else
    const int rc = fseeko(f->fp, (off_t)offset, whence);
#endif
    if (rc == 0) return MZ_OK;
    f->failed = true;
    return MZ_SEEK_ERROR;
}


/** @brief Stav proudu pro minizip-ng. @return MZ_OK, nebo MZ_STREAM_ERROR. */
static int32_t file_stream_error(void *stream)
{
    return ((st_FILE_STREAM *)stream)->failed ? MZ_STREAM_ERROR : MZ_OK;
}


/** @brief Rozhraní proudu; otevření, čtení a zavření přes minizip-ng se nepoužívá. */
static mz_stream_vtbl s_file_vtbl = {
    .is_open = file_stream_is_open,
    .write = file_stream_write,
    .tell = file_stream_tell,
    .seek = file_stream_seek,
    .error = file_stream_error,
};


/**
 * @brief Dokončí archiv a zavře dočasný soubor.
 * @param io Handle zápisu do souboru; opakované volání nic neudělá.
 * @return true = všechna data přijal souborový systém; false = chyba kteréhokoli
 *         zápisu nebo zavření (i po opakovaném volání).
 */
static bool file_finish(snapshot_io_t *io)
{
    st_FILE_STREAM *f = io->file;
    if (!f->fp) return !f->failed;
    if (io->handle && mz_zip_writer_close(io->handle) != MZ_OK) f->failed = true;
#ifdef MZTEST_HEADLESS
    if (s_test_disk_space >= 0 && ftell(f->fp) > s_test_disk_space) f->failed = true;
#endif
    if (ferror(f->fp)) f->failed = true;
    if (fclose(f->fp) != 0) f->failed = true;
    f->fp = NULL;
    return !f->failed;
}


/**
 * @brief Založí vedle cíle nový dočasný soubor `<cíl>.XXXXXX`, chybějící adresář vytvoří.
 * @param filepath Cíl (UTF-8).
 * @param[out] out_tmp Jméno dočasného souboru (g_free()); při chybě se nemění.
 * @return Soubor otevřený pro binární zápis, NULL = chyba (soubor pak neexistuje).
 */
static FILE *file_create_temp(const char *filepath, char **out_tmp)
{
    char *dir = g_path_get_dirname(filepath);
    if (!g_file_test(dir, G_FILE_TEST_EXISTS)) (void)g_mkdir_with_parents(dir, 0755);
    g_free(dir);

    char *tmp = g_strconcat(filepath, ".XXXXXX", NULL);
    const int fd = g_mkstemp_full(tmp, O_RDWR | O_BINARY, 0666);
    FILE *fp = (fd >= 0) ? fdopen(fd, "wb") : NULL;
    if (!fp) {
        SNAP_ERR("io", "cannot create a temporary file next to '%s': %s", filepath, g_strerror(errno));
        if (fd >= 0) {
            close(fd);
            g_unlink(tmp);
        }
        g_free(tmp);
        return NULL;
    }
    *out_tmp = tmp;
    return fp;
}


snapshot_io_t *snapshot_io_open_write(const char *filepath, int compression_level)
{
    if (!filepath) return NULL;

    void *writer = mz_zip_writer_create();
    if (!writer) return NULL;

    /* Nastavení kompresní metody a úrovně */
    mz_zip_writer_set_compress_method(writer, MZ_COMPRESS_METHOD_DEFLATE);
    mz_zip_writer_set_compress_level(writer, (int16_t)compression_level);

    char *tmp = NULL;
    FILE *fp = file_create_temp(filepath, &tmp);
    if (!fp) {
        mz_zip_writer_delete(&writer);
        return NULL;
    }

    snapshot_io_t *io = g_new0(snapshot_io_t, 1);
    io->file = g_new0(st_FILE_STREAM, 1);
    io->file->stream.vtbl = &s_file_vtbl;
    io->file->fp = fp;
    io->target = g_strdup(filepath);
    io->tmp = tmp;
    io->handle = writer;
    io->writing = true;
    io->compression_level = compression_level;
    io->written_names = g_ptr_array_new_with_free_func(g_free);
    io->written_data = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);

    int32_t err = mz_zip_writer_open(writer, io->file, 0);
    if (err != MZ_OK) {
        SNAP_ERR("io", "cannot start the archive '%s' (err=%d)", filepath, err);
        snapshot_io_close(io);
        return NULL;
    }
    return io;
}


en_SNAPSHOT_RESULT snapshot_io_commit(snapshot_io_t *io, bool overwrite)
{
    if (!io || !io->file) {
        SNAP_ERR("io", "commit called on a handle that does not write to a file");
        snapshot_io_close(io);
        return SNAPSHOT_ERR_IO;
    }

    en_SNAPSHOT_RESULT res = SNAPSHOT_OK;
    bool reserved = false;
    if (!file_finish(io)) {
        SNAP_ERR("io", "cannot write '%s' (disk full?)", io->target);
        res = SNAPSHOT_ERR_IO;
    } else if (!overwrite) {
        /* Jméno zabere prázdný soubor: co na cestě vzniklo mezitím, přejmenování nepřepíše. */
        const int fd = g_open(io->target, O_WRONLY | O_CREAT | O_EXCL | O_BINARY, 0666);
        reserved = (fd >= 0);
        if (reserved) close(fd);
        else res = (errno == EEXIST) ? SNAPSHOT_ERR_EXISTS : SNAPSHOT_ERR_IO;
    }

    /* GLib i ve Windows přepíše existující soubor; když to nejde, původní zůstane. */
    if (res == SNAPSHOT_OK && g_rename(io->tmp, io->target) != 0) {
        SNAP_ERR("io", "cannot replace '%s': %s", io->target, g_strerror(errno));
        if (reserved) g_unlink(io->target);
        res = SNAPSHOT_ERR_IO;
    }
    if (res == SNAPSHOT_OK) g_clear_pointer(&io->tmp, g_free);
    snapshot_io_close(io);
    return res;
}


snapshot_io_t *snapshot_io_open_read(const char *filepath)
{
    if (!filepath) return NULL;

    void *reader = mz_zip_reader_create();
    if (!reader) return NULL;

    int32_t err = mz_zip_reader_open_file(reader, filepath);
    if (err != MZ_OK) {
        SNAP_ERR("io", "cannot open file for reading: %s (err=%d)", filepath, err);
        mz_zip_reader_delete(&reader);
        return NULL;
    }

    snapshot_io_t *io = g_new0(snapshot_io_t, 1);
    io->handle = reader;
    io->writing = false;

    return io;
}


void snapshot_io_close(snapshot_io_t *io)
{
    if (!io) return;

    if (io->hash) {
        g_checksum_free(io->hash);
        g_free(io);
        return;
    }

    /* Surový zápis nebo čtení: ZIP handle není; rozpracovaný obraz se zahodí. */
    if (io->raw_w || (!io->writing && io->raw_r)) {
        snapshot_raw_free(io->raw_w);
        g_free(io);
        return;
    }

    if (io->writing) {
        if (io->file) {
            (void)file_finish(io);
            if (io->tmp) g_unlink(io->tmp);
            g_free(io->tmp);
            g_free(io->target);
            g_free(io->file);
        } else {
            mz_zip_writer_close(io->handle);
        }
        mz_zip_writer_delete(&io->handle);
        if (io->written_names) g_ptr_array_free(io->written_names, TRUE);
        if (io->written_data) g_ptr_array_free(io->written_data, TRUE);
    } else {
        mz_zip_reader_close(io->handle);
        mz_zip_reader_delete(&io->handle);
    }

    /* Buffer-backed handle drží navíc vlastní mem stream
     * (vlastní jak writer-side rostoucí buffer, tak reader-side
     * read-only view). V obou případech jej uvolníme zde. */
    if (io->mem_stream) {
        mz_stream_mem_close(io->mem_stream);
        mz_stream_mem_delete(&io->mem_stream);
    }

    g_free(io);
}


/* ========================================================================= */
/*                       Buffer-based open / close                            */
/* ========================================================================= */

snapshot_io_t *snapshot_io_open_write_buffer(int compression_level)
{
    /* 1. Vytvořit prázdný mem stream (rostoucí, bez prealokovaného bufferu) */
    void *stream = mz_stream_mem_create();
    if (!stream) return NULL;

    /* Implicitní grow_size minizip-ng je typicky 4 KB; pro snapshot
     * (desítky až stovky KB) volíme větší krok, aby se snížil počet
     * realokací. */
    mz_stream_mem_set_grow_size(stream, 64 * 1024);

    /* 2. Otevřít stream v režimu zápisu (CREATE) */
    int32_t err = mz_stream_mem_open(stream, NULL,
                                     MZ_OPEN_MODE_CREATE | MZ_OPEN_MODE_WRITE);
    if (err != MZ_OK) {
        SNAP_ERR("io", "mem stream open (write) failed (err=%d)", err);
        mz_stream_mem_delete(&stream);
        return NULL;
    }

    /* 3. Vytvořit ZIP writer nad streamem */
    void *writer = mz_zip_writer_create();
    if (!writer) {
        mz_stream_mem_close(stream);
        mz_stream_mem_delete(&stream);
        return NULL;
    }

    mz_zip_writer_set_compress_method(writer, MZ_COMPRESS_METHOD_DEFLATE);
    mz_zip_writer_set_compress_level(writer, (int16_t)compression_level);

    err = mz_zip_writer_open(writer, stream, 0);
    if (err != MZ_OK) {
        SNAP_ERR("io", "zip writer open over mem stream failed (err=%d)", err);
        mz_zip_writer_delete(&writer);
        mz_stream_mem_close(stream);
        mz_stream_mem_delete(&stream);
        return NULL;
    }

    snapshot_io_t *io = g_new0(snapshot_io_t, 1);
    io->handle = writer;
    io->writing = true;
    io->is_buffer = true;
    io->mem_stream = stream;
    io->compression_level = compression_level;
    io->written_names = g_ptr_array_new_with_free_func(g_free);
    io->written_data = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);

    return io;
}


snapshot_io_t *snapshot_io_open_read_buffer(const uint8_t *data, size_t size)
{
    if (!data || size == 0) return NULL;

    /* int32_t je interní typ minizip-ng pro velikost streamu */
    if (size > (size_t)INT32_MAX) {
        SNAP_ERR("io", "input buffer too large (%zu B)", size);
        return NULL;
    }

    /* 1. Vytvořit mem stream nad poskytnutou pamětí (read-only view) */
    void *stream = mz_stream_mem_create();
    if (!stream) return NULL;

    /* set_buffer NEkopíruje - vystaví read-only pohled na (data, size).
     * mz_stream_mem cast-uje void* dovnitř; const odlomíme pouze pro toto
     * API volání. Naše API kontrakt: read-only používání, žádný write. */
    mz_stream_mem_set_buffer(stream, (void *)data, (int32_t)size);

    int32_t err = mz_stream_mem_open(stream, NULL, MZ_OPEN_MODE_READ);
    if (err != MZ_OK) {
        SNAP_ERR("io", "mem stream open (read) failed (err=%d)", err);
        mz_stream_mem_delete(&stream);
        return NULL;
    }

    /* 2. Vytvořit ZIP reader nad streamem */
    void *reader = mz_zip_reader_create();
    if (!reader) {
        mz_stream_mem_close(stream);
        mz_stream_mem_delete(&stream);
        return NULL;
    }

    err = mz_zip_reader_open(reader, stream);
    if (err != MZ_OK) {
        /* Typicky znamená korupci dat nebo to není ZIP */
        SNAP_ERR("io", "zip reader open over mem stream failed (err=%d)", err);
        mz_zip_reader_delete(&reader);
        mz_stream_mem_close(stream);
        mz_stream_mem_delete(&stream);
        return NULL;
    }

    snapshot_io_t *io = g_new0(snapshot_io_t, 1);
    io->handle = reader;
    io->writing = false;
    io->is_buffer = true;
    io->mem_stream = stream;

    return io;
}


en_SNAPSHOT_RESULT snapshot_io_close_to_buffer(snapshot_io_t *io,
                                              uint8_t **out_data,
                                              size_t *out_size)
{
    if (out_data) *out_data = NULL;
    if (out_size) *out_size = 0;

    if (!io || !out_data || !out_size) {
        /* Pokud handle není NULL, přesto se musí korektně zavřít */
        if (io) snapshot_io_close(io);
        return SNAPSHOT_ERR_IO;
    }

    if (!io->writing || !io->is_buffer || !io->mem_stream) {
        SNAP_ERR("io", "close_to_buffer called on non-buffer-writer handle");
        snapshot_io_close(io);
        return SNAPSHOT_ERR_IO;
    }

    /* 1. Zavřít ZIP writer - central directory se zapíše do streamu */
    int32_t err = mz_zip_writer_close(io->handle);
    if (err != MZ_OK) {
        SNAP_ERR("io", "zip writer close failed (err=%d)", err);
        /* Stále uvolnit zbytek (po zápisu central dir chyba bývá vzácná) */
        snapshot_io_close(io);
        return SNAPSHOT_ERR_ZIP;
    }

    /* 2. Vytáhnout pointer a délku z mem streamu */
    const void *buf = NULL;
    int32_t len = 0;
    int32_t rc = mz_stream_mem_get_buffer(io->mem_stream, &buf);
    if (rc != MZ_OK || !buf) {
        SNAP_ERR("io", "mem stream get_buffer failed (rc=%d)", rc);
        snapshot_io_close(io);
        return SNAPSHOT_ERR_IO;
    }
    mz_stream_mem_get_buffer_length(io->mem_stream, &len);
    if (len <= 0) {
        SNAP_ERR("io", "mem stream produced empty buffer (len=%d)", len);
        snapshot_io_close(io);
        return SNAPSHOT_ERR_IO;
    }

    /* 3. Zkopírovat data do nově alokovaného bufferu, který přebírá volající.
     *    Konvence g_malloc/g_free sjednocena s ostatním snapshot API
     *    (viz snapshot_extract_screenshot). */
    uint8_t *copy = g_malloc((size_t)len);
    if (!copy) {
        snapshot_io_close(io);
        return SNAPSHOT_ERR_ALLOC;
    }
    memcpy(copy, buf, (size_t)len);

    /* 4. Uvolnit handle - writer i mem stream. mz_zip_writer_close uz
     *    proběhl, takže mz_zip_writer_delete jen uvolní strukturu;
     *    sentinel uvnitř snapshot_io_close vyhodnotí znovu close (no-op
     *    pro již zavřený writer u minizip-ng). */
    mz_zip_writer_delete(&io->handle);
    /* Zabraň double-close v snapshot_io_close - handle už je NULL po delete. */
    if (io->written_names) g_ptr_array_free(io->written_names, TRUE);
    if (io->written_data) g_ptr_array_free(io->written_data, TRUE);
    io->written_names = NULL;
    io->written_data = NULL;
    mz_stream_mem_close(io->mem_stream);
    mz_stream_mem_delete(&io->mem_stream);
    g_free(io);

    *out_data = copy;
    *out_size = (size_t)len;
    return SNAPSHOT_OK;
}


/* ========================================================================= */
/*                          Hashovací režim                                  */
/* ========================================================================= */

snapshot_io_t *snapshot_io_open_hash(void)
{
    snapshot_io_t *io = g_new0(snapshot_io_t, 1);
    io->writing = true;
    io->hash = g_checksum_new(G_CHECKSUM_SHA256);
    return io;
}


en_SNAPSHOT_RESULT snapshot_io_close_hash(snapshot_io_t *io, char *out_hex, size_t out_size)
{
    if (out_hex && out_size) out_hex[0] = '\0';
    if (!io || !io->hash) {
        if (io) snapshot_io_close(io);
        return SNAPSHOT_ERR_IO;
    }
    const char *hex = g_checksum_get_string(io->hash);
    en_SNAPSHOT_RESULT res = SNAPSHOT_OK;
    if (!out_hex || out_size <= strlen(hex)) res = SNAPSHOT_ERR_IO;
    else g_strlcpy(out_hex, hex, out_size);
    snapshot_io_close(io);
    return res;
}


/* ========================================================================= */
/*                              Zápis                                        */
/* ========================================================================= */

en_SNAPSHOT_RESULT snapshot_io_write_bin(snapshot_io_t *io,
                                        const char *entry_name,
                                        const uint8_t *data,
                                        size_t size)
{
    if (!io || !io->writing || !entry_name || !data) return SNAPSHOT_ERR_IO;
    if (!io_validate_entry_name(entry_name)) return SNAPSHOT_ERR_IO;

    if (io->hash) {
        /* Jméno s nulou a délka (8 bajtů LE) oddělují entries, takže stejná
         * data rozdělená jinak dají jiný hash. */
        guint8 len_le[8];
        guint64 len = (guint64)size;
        for (int i = 0; i < 8; i++) len_le[i] = (guint8)(len >> (8 * i));
        g_checksum_update(io->hash, (const guchar *)entry_name, (gssize)strlen(entry_name) + 1);
        g_checksum_update(io->hash, len_le, sizeof(len_le));
        if (size) g_checksum_update(io->hash, data, (gssize)size);
        return SNAPSHOT_OK;
    }

    if (io->raw_w) {
        raw_append(io, io->raw_r, entry_name, data, size);
        return SNAPSHOT_OK;
    }

    /* Připravit file_info pro nový entry */
    mz_zip_file file_info;
    memset(&file_info, 0, sizeof(file_info));
    file_info.filename = entry_name;
    file_info.compression_method = MZ_COMPRESS_METHOD_DEFLATE;
    file_info.modified_date = time(NULL);

    int32_t err = mz_zip_writer_add_buffer(io->handle, data, (int32_t)size, &file_info);
    if (err != MZ_OK) {
        SNAP_ERR("io", "write error '%s' (err=%d)", entry_name, err);
        return SNAPSHOT_ERR_ZIP;
    }

    /* Uložit kopii dat pro výpočet checksumu */
    if (io->written_names && strcmp(entry_name, "manifest.xml") != 0) {
        g_ptr_array_add(io->written_names, g_strdup(entry_name));
        g_ptr_array_add(io->written_data, g_bytes_new(data, size));
    }

    return SNAPSHOT_OK;
}


en_SNAPSHOT_RESULT snapshot_io_write_xml(snapshot_io_t *io,
                                        const char *entry_name,
                                        const char *xml_string)
{
    if (!io || !xml_string) return SNAPSHOT_ERR_IO;

    size_t len = strlen(xml_string);
    return snapshot_io_write_bin(io, entry_name, (const uint8_t *)xml_string, len);
}


/* ========================================================================= */
/*                              Čtení                                        */
/* ========================================================================= */

en_SNAPSHOT_RESULT snapshot_io_read_bin(snapshot_io_t *io,
                                       const char *entry_name,
                                       uint8_t **out_data,
                                       size_t *out_size)
{
    if (!io || io->writing || !entry_name || !out_data || !out_size)
        return SNAPSHOT_ERR_IO;

    if (io->raw_r) {
        const st_RAW_ENTRY *e = raw_find(io->raw_r, entry_name);
        if (!e) return SNAPSHOT_ERR_MISSING_FILE;
        /* aspoň 1 B: g_malloc(0) vrací NULL a volající NULL bere jako chybu */
        uint8_t *buf = g_malloc(e->size ? e->size : 1);
        raw_copy_out(io->raw_r, e, buf);
        *out_data = buf;
        *out_size = e->size;
        return SNAPSHOT_OK;
    }

    /* Najít entry v archivu */
    int32_t err = mz_zip_reader_locate_entry(io->handle, entry_name, 0);
    if (err != MZ_OK) {
        return SNAPSHOT_ERR_MISSING_FILE;
    }

    /* Otevřít entry pro čtení */
    err = mz_zip_reader_entry_open(io->handle);
    if (err != MZ_OK) {
        SNAP_ERR("io", "cannot open entry '%s' (err=%d)", entry_name, err);
        return SNAPSHOT_ERR_ZIP;
    }

    /* Zjistit velikost */
    int32_t buf_len = mz_zip_reader_entry_save_buffer_length(io->handle);
    if (buf_len < 0) {
        mz_zip_reader_entry_close(io->handle);
        SNAP_ERR("io", "cannot get size of entry '%s'", entry_name);
        return SNAPSHOT_ERR_ZIP;
    }

    /* Kontrola velikosti */
    if ((size_t)buf_len > SNAPSHOT_MAX_ARCHIVE_SIZE) {
        mz_zip_reader_entry_close(io->handle);
        SNAP_ERR("io", "entry '%s' is too large (%d B)", entry_name, buf_len);
        return SNAPSHOT_ERR_CORRUPTED;
    }

    /* Alokovat buffer a přečíst data */
    uint8_t *buffer = g_malloc(buf_len);
    if (!buffer) {
        mz_zip_reader_entry_close(io->handle);
        return SNAPSHOT_ERR_ALLOC;
    }

    err = mz_zip_reader_entry_save_buffer(io->handle, buffer, buf_len);
    mz_zip_reader_entry_close(io->handle);

    if (err != MZ_OK) {
        g_free(buffer);
        SNAP_ERR("io", "read error in entry '%s' (err=%d)", entry_name, err);
        return SNAPSHOT_ERR_ZIP;
    }

    *out_data = buffer;
    *out_size = (size_t)buf_len;
    return SNAPSHOT_OK;
}


en_SNAPSHOT_RESULT snapshot_io_read_bin_into(snapshot_io_t *io,
                                            const char *entry_name,
                                            uint8_t *buffer,
                                            size_t buffer_size)
{
    uint8_t *data = NULL;
    size_t data_size = 0;

    /* Surový obraz: rovnou do cílového bufferu, bez mezikopie. */
    if (io && !io->writing && io->raw_r && entry_name && buffer) {
        const st_RAW_ENTRY *e = raw_find(io->raw_r, entry_name);
        if (!e) return SNAPSHOT_ERR_MISSING_FILE;
        if (e->size != buffer_size) {
            SNAP_ERR("io", "size of '%s' mismatch: expected %zu, got %zu",
                     entry_name, buffer_size, e->size);
            return SNAPSHOT_ERR_CORRUPTED;
        }
        raw_copy_out(io->raw_r, e, buffer);
        return SNAPSHOT_OK;
    }

    en_SNAPSHOT_RESULT result = snapshot_io_read_bin(io, entry_name, &data, &data_size);
    if (result != SNAPSHOT_OK) return result;

    /* Ověřit velikost */
    if (data_size != buffer_size) {
        SNAP_ERR("io", "size of '%s' mismatch: expected %zu, got %zu",
                 entry_name, buffer_size, data_size);
        g_free(data);
        return SNAPSHOT_ERR_CORRUPTED;
    }

    memcpy(buffer, data, data_size);
    g_free(data);
    return SNAPSHOT_OK;
}


en_SNAPSHOT_RESULT snapshot_io_read_xml(snapshot_io_t *io,
                                       const char *entry_name,
                                       char **out_xml_string)
{
    uint8_t *data = NULL;
    size_t data_size = 0;

    en_SNAPSHOT_RESULT result = snapshot_io_read_bin(io, entry_name, &data, &data_size);
    if (result != SNAPSHOT_OK) return result;

    /* Přidat null terminator */
    char *str = g_malloc(data_size + 1);
    if (!str) {
        g_free(data);
        return SNAPSHOT_ERR_ALLOC;
    }

    memcpy(str, data, data_size);
    str[data_size] = '\0';
    g_free(data);

    *out_xml_string = str;
    return SNAPSHOT_OK;
}


bool snapshot_io_entry_exists(snapshot_io_t *io, const char *entry_name)
{
    if (!io || io->writing || !entry_name) return false;
    if (io->raw_r) return raw_find(io->raw_r, entry_name) != NULL;

    int32_t err = mz_zip_reader_locate_entry(io->handle, entry_name, 0);
    return (err == MZ_OK);
}


/* ========================================================================= */
/*                           SHA-256 checksum                                */
/* ========================================================================= */

/**
 * Porovnávací funkce pro qsort — abecední řazení názvů entries
 */
static int compare_entry_names(const void *a, const void *b)
{
    const char *name_a = *(const char **)a;
    const char *name_b = *(const char **)b;
    return strcmp(name_a, name_b);
}


/**
 * Výpočet checksumu ze zapsaných dat (writer mode)
 */
static char *compute_checksum_from_written_data(snapshot_io_t *io)
{
    if (!io->written_names || io->written_names->len == 0) return NULL;

    /* Vytvořit pole indexů seřazených dle jmen */
    guint count = io->written_names->len;
    guint *sorted_indices = g_new(guint, count);
    for (guint i = 0; i < count; i++) sorted_indices[i] = i;

    /* Seřadit indexy dle jmen */
    /* Bubble sort — jednoduchý pro malý počet entries */
    for (guint i = 0; i < count - 1; i++) {
        for (guint j = 0; j < count - i - 1; j++) {
            const char *a = g_ptr_array_index(io->written_names, sorted_indices[j]);
            const char *b = g_ptr_array_index(io->written_names, sorted_indices[j + 1]);
            if (strcmp(a, b) > 0) {
                guint tmp = sorted_indices[j];
                sorted_indices[j] = sorted_indices[j + 1];
                sorted_indices[j + 1] = tmp;
            }
        }
    }

    GChecksum *checksum = g_checksum_new(G_CHECKSUM_SHA256);
    for (guint i = 0; i < count; i++) {
        GBytes *bytes = g_ptr_array_index(io->written_data, sorted_indices[i]);
        gsize size;
        const guint8 *data = g_bytes_get_data(bytes, &size);
        g_checksum_update(checksum, data, size);
    }

    const char *hex = g_checksum_get_string(checksum);
    char *result = g_strdup(hex);

    g_checksum_free(checksum);
    g_free(sorted_indices);

    return result;
}


/**
 * Výpočet checksumu z archivu (reader mode)
 */
static char *compute_checksum_from_archive(snapshot_io_t *io)
{
    /* Shromáždit názvy všech entries kromě manifest.xml */
    GPtrArray *entry_names = g_ptr_array_new_with_free_func(g_free);

    int32_t err = mz_zip_reader_goto_first_entry(io->handle);
    while (err == MZ_OK) {
        mz_zip_file *file_info = NULL;
        if (mz_zip_reader_entry_get_info(io->handle, &file_info) == MZ_OK && file_info->filename) {
            if (strcmp(file_info->filename, "manifest.xml") != 0) {
                g_ptr_array_add(entry_names, g_strdup(file_info->filename));
            }
        }
        err = mz_zip_reader_goto_next_entry(io->handle);
    }

    g_ptr_array_sort(entry_names, compare_entry_names);

    GChecksum *checksum = g_checksum_new(G_CHECKSUM_SHA256);
    if (!checksum) {
        g_ptr_array_free(entry_names, TRUE);
        return NULL;
    }

    for (guint i = 0; i < entry_names->len; i++) {
        const char *name = g_ptr_array_index(entry_names, i);

        err = mz_zip_reader_locate_entry(io->handle, name, 0);
        if (err != MZ_OK) continue;

        err = mz_zip_reader_entry_open(io->handle);
        if (err != MZ_OK) continue;

        uint8_t buf[8192];
        int32_t bytes_read;
        while ((bytes_read = mz_zip_reader_entry_read(io->handle, buf, sizeof(buf))) > 0) {
            g_checksum_update(checksum, buf, bytes_read);
        }

        mz_zip_reader_entry_close(io->handle);
    }

    const char *hex = g_checksum_get_string(checksum);
    char *result = g_strdup(hex);

    g_checksum_free(checksum);
    g_ptr_array_free(entry_names, TRUE);

    return result;
}


char *snapshot_io_compute_checksum(snapshot_io_t *io)
{
    if (!io) return NULL;
    /* Surový obraz kontrolní součet nemá (jen paměť procesu). */
    if (io->raw_w || io->raw_r) return NULL;

    if (io->writing) {
        return compute_checksum_from_written_data(io);
    } else {
        return compute_checksum_from_archive(io);
    }
}
