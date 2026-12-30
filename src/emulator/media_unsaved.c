/**
 * @file   media_unsaved.c
 * @brief  Neuložitelné změny médií: důvod selhání uložení a výslovné zahození.
 *
 * Kontrakt v media_unsaved.h.
 */

#include "media_unsaved.h"

#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#include <glib.h>

#include "main.h"                        /* g_sdlapp (adresář profilu) */
#include "libs/sdlapp/sdlapp.h"
#include "libs/sdlapp/sdlapp_paths.h"


/** @brief Zámek záznamu posledního selhání a čítačů generací (statický GMutex nepotřebuje init). */
static GMutex s_lock;
/**
 * @brief Pořadová čísla vložení médií (pod s_lock).
 *
 * Mimo struktury zařízení: přežijí vynulování mechaniky při vysunutí
 * i memset při inicializaci zařízení. Mění je jen
 * media_unsaved_generation_bump().
 */
static uint32_t s_gen[MEDIA_UNSAVED_KIND_COUNT][MEDIA_UNSAVED_INDEX_COUNT];
/** @brief Poslední selhání uložení (pod s_lock). */
static st_MEDIA_UNSAVED_ERROR s_last;
/** @brief true = běží zásah s výslovným zahozením (jen vlákno zásahu). */
static bool s_discarding = false;
/** @brief Média, jejichž zahození běžící zásah smí (media_unsaved_discard_begin()). */
static st_MEDIA_UNSAVED_ALLOW s_allow;
/** @brief Média, jejichž změněný soubor smí běžící zásah přepsat (media_unsaved_overwrite_begin()). */
static st_MEDIA_UNSAVED_ALLOW s_overwrite;
/** @brief Bitová maska zahozených médií podle druhu (bit = číslo média). */
static unsigned s_discarded[MEDIA_UNSAVED_KIND_COUNT];

/** @brief Nejvyšší počet zahozených médií v jednom zásahu (FDD 8, QD, MZ-1R18, 2 Peziky). */
#define MEDIA_UNSAVED_DISCARD_MAX 12

/** @brief Zahozené médium běžícího nebo posledního zásahu. */
typedef struct st_MEDIA_UNSAVED_DISCARDED {
    en_MEDIA_UNSAVED_KIND kind;                         /**< Médium. */
    int                   index;                        /**< Číslo média. */
    char                  path[MEDIA_UNSAVED_PATH_MAX]; /**< Soubor média. */
    char                  reason[MEDIA_UNSAVED_REASON_MAX]; /**< Důvod selhání uložení. */
} st_MEDIA_UNSAVED_DISCARDED;

/** @brief Zahozená média (jen vlákno zásahu). */
static st_MEDIA_UNSAVED_DISCARDED s_list[MEDIA_UNSAVED_DISCARD_MAX];
/** @brief Počet položek s_list. */
static int s_list_count = 0;

/**
 * @brief Příznak neuložených změn vynulovaný zahozením (media_unsaved_discard_clear_updated()).
 *
 * Invariant: `updated` ukazuje do struktury média, které mělo při zahození
 * generaci `generation`; dokud se generace nezměnila, médium drží totéž
 * vložení a adresa platí.
 */
typedef struct st_MEDIA_UNSAVED_CLEARED {
    en_MEDIA_UNSAVED_KIND kind;       /**< Médium. */
    int                   index;      /**< Číslo média. */
    uint32_t              generation; /**< Generace média při vynulování. */
    int                  *updated;    /**< Vynulovaný příznak (vrátí se na 1 při odmítnutí). */
} st_MEDIA_UNSAVED_CLEARED;

/** @brief Příznaky vynulované běžícím zásahem (jen vlákno zásahu). */
static st_MEDIA_UNSAVED_CLEARED s_cleared[MEDIA_UNSAVED_DISCARD_MAX];
/** @brief Počet položek s_cleared. */
static int s_cleared_count = 0;


void media_unsaved_note(en_MEDIA_UNSAVED_KIND kind, int index, const char *path, const char *fmt, ...)
{
    char reason[MEDIA_UNSAVED_REASON_MAX];
    reason[0] = '\0';
    if (fmt) {
        va_list args;
        va_start(args, fmt);
        g_vsnprintf(reason, sizeof(reason), fmt, args);
        va_end(args);
    }
    g_mutex_lock(&s_lock);
    s_last.valid = true;
    s_last.kind = kind;
    s_last.index = index;
    s_last.file_changed = false;
    g_strlcpy(s_last.path, path ? path : "", sizeof(s_last.path));
    g_strlcpy(s_last.reason, reason, sizeof(s_last.reason));
    g_mutex_unlock(&s_lock);
}


char *media_unsaved_changed_reason(const st_GENERIC_DRIVER_RESCUE *rescue)
{
    static const char what[] = "the file changed on the disk since it was inserted or last saved (another program or another medium wrote to it), so it was not overwritten";
    const char *path = generic_driver_rescue_path(rescue);
    if (rescue->fail_phase == GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN && path)
        return g_strdup_printf("%s; a complete copy of the image is in '%s'", what, path);
    if (path)
        return g_strdup_printf("%s; a new copy could not be written (%s: %s), an older one is in '%s'", what,
                               generic_driver_save_phase_name(rescue->fail_phase), g_strerror(rescue->fail_errno), path);
    return g_strdup_printf("%s; a copy of the image could not be written either (%s: %s)", what,
                           generic_driver_save_phase_name(rescue->fail_phase), g_strerror(rescue->fail_errno));
}


void media_unsaved_note_file_changed(void)
{
    g_mutex_lock(&s_lock);
    s_last.file_changed = s_last.valid;
    g_mutex_unlock(&s_lock);
}


void media_unsaved_note_kind(en_MEDIA_UNSAVED_KIND kind, int index)
{
    g_mutex_lock(&s_lock);
    if (s_last.valid && s_last.kind == MEDIA_UNSAVED_KIND_NONE) {
        s_last.kind = kind;
        s_last.index = index;
    }
    g_mutex_unlock(&s_lock);
}


void media_unsaved_note_clear(void)
{
    g_mutex_lock(&s_lock);
    memset(&s_last, 0, sizeof(s_last));
    g_mutex_unlock(&s_lock);
}


bool media_unsaved_last(st_MEDIA_UNSAVED_ERROR *out)
{
    g_mutex_lock(&s_lock);
    *out = s_last;
    g_mutex_unlock(&s_lock);
    return out->valid;
}


const char *media_unsaved_kind_name(en_MEDIA_UNSAVED_KIND kind, int index, char *buf, unsigned size)
{
    switch (kind) {
        case MEDIA_UNSAVED_KIND_FDD:
            g_snprintf(buf, size, "FDD %d", index);
            break;
        case MEDIA_UNSAVED_KIND_QD:
            g_snprintf(buf, size, "Quick Disk");
            break;
        case MEDIA_UNSAVED_KIND_MZ1R18:
            g_snprintf(buf, size, "MZ-1R18");
            break;
        case MEDIA_UNSAVED_KIND_PEZIK:
            /* RAMDISK_PEZIK_68 = 0, RAMDISK_PEZIK_E8 = 1 (ramdisk.h) */
            g_snprintf(buf, size, "Pezik %s", index ? "0E8h" : "68h");
            break;
        case MEDIA_UNSAVED_KIND_RRD:
            g_snprintf(buf, size, "RRD 1.1");
            break;
        default:
            g_snprintf(buf, size, "RAM disk");
            break;
    }
    return buf;
}


void media_unsaved_discard_begin(const st_MEDIA_UNSAVED_ALLOW *allow)
{
    s_discarding = true;
    if (allow) s_allow = *allow;
    else memset(&s_allow, 0, sizeof(s_allow));
    s_list_count = 0;
    s_cleared_count = 0;
    memset(s_discarded, 0, sizeof(s_discarded));
}


int media_unsaved_discard_end(bool committed)
{
    s_discarding = false;
    memset(s_discarded, 0, sizeof(s_discarded));
    memset(&s_allow, 0, sizeof(s_allow));
    if (!committed) {
        /* Odmítnutý zásah: médium, které zůstalo vložené, má své změny dál
         * (příznak zpět); zavřené nebo vyměněné médium má jinou generaci. */
        for (int i = 0; i < s_cleared_count; i++) {
            const st_MEDIA_UNSAVED_CLEARED *c = &s_cleared[i];
            if (c->updated && c->generation == media_unsaved_generation(c->kind, c->index)) {
                *c->updated = 1;
                char name[32];
                media_unsaved_kind_name(c->kind, c->index, name, sizeof(name));
                fprintf(stderr, "%s: the request was not done, its unsaved changes are kept\n", name);
            }
        }
        s_cleared_count = 0;
        s_list_count = 0;
        return 0;
    }
    s_cleared_count = 0;
    for (int i = 0; i < s_list_count; i++) {
        const st_MEDIA_UNSAVED_DISCARDED *d = &s_list[i];
        char name[32];
        media_unsaved_kind_name(d->kind, d->index, name, sizeof(name));
        fprintf(stderr, "%s: the unsaved changes of '%s' were discarded on request (they could not be saved%s%s)\n",
                name, d->path, d->reason[0] ? ": " : "", d->reason);
    }
    return s_list_count;
}


/** @brief Dopředná deklarace (definice u media_unsaved_discard_failed()). */
static unsigned media_unsaved_bit(int index);


int media_unsaved_discard_keep_unreleased(void)
{
    if (!s_discarding) return 0;
    int kept = 0;
    int w = 0;
    for (int i = 0; i < s_cleared_count; i++) {
        const st_MEDIA_UNSAVED_CLEARED c = s_cleared[i];
        if (!c.updated || c.generation != media_unsaved_generation(c.kind, c.index)) {
            s_cleared[w++] = c;     /* médium se zavřelo nebo vyměnilo: zahození platí */
            continue;
        }
        *c.updated = 1;
        kept++;
        s_discarded[c.kind] &= ~media_unsaved_bit(c.index);
        int lw = 0;
        for (int j = 0; j < s_list_count; j++)
            if (s_list[j].kind != c.kind || s_list[j].index != c.index) s_list[lw++] = s_list[j];
        s_list_count = lw;
        char name[32];
        media_unsaved_kind_name(c.kind, c.index, name, sizeof(name));
        fprintf(stderr, "%s: the request did not close the medium, its unsaved changes are kept\n", name);
    }
    s_cleared_count = w;
    return kept;
}


bool media_unsaved_discarded_get(int i, en_MEDIA_UNSAVED_KIND *kind, int *index)
{
    if (i < 0 || i >= s_list_count) return false;
    if (kind) *kind = s_list[i].kind;
    if (index) *index = s_list[i].index;
    return true;
}


bool media_unsaved_discarding(void)
{
    return s_discarding;
}


/**
 * @brief Bit média v masce s_discarded.
 * @param index Číslo média (mimo 0-31 = bit 31).
 * @return Maska s jedním bitem.
 */
static unsigned media_unsaved_bit(int index)
{
    return (index >= 0 && index < 31) ? (1u << index) : (1u << 31);
}


/**
 * @brief Je druh a číslo média v rozsahu čítačů a masek?
 * @param kind  Médium.
 * @param index Číslo média.
 * @return true = FDD až PEZIK a číslo 0 až 30.
 */
static bool media_unsaved_slot_valid(en_MEDIA_UNSAVED_KIND kind, int index)
{
    return kind > MEDIA_UNSAVED_KIND_NONE && kind < MEDIA_UNSAVED_KIND_COUNT
           && index >= 0 && index < MEDIA_UNSAVED_INDEX_COUNT;
}


uint32_t media_unsaved_generation(en_MEDIA_UNSAVED_KIND kind, int index)
{
    if (!media_unsaved_slot_valid(kind, index)) return 0;
    g_mutex_lock(&s_lock);
    uint32_t g = s_gen[kind][index];
    g_mutex_unlock(&s_lock);
    return g;
}


void media_unsaved_generation_bump(en_MEDIA_UNSAVED_KIND kind, int index)
{
    if (!media_unsaved_slot_valid(kind, index)) return;
    g_mutex_lock(&s_lock);
    s_gen[kind][index]++; /* bez znaménka: přetečení je definované, porovnává se rovnost */
    g_mutex_unlock(&s_lock);
}


void media_unsaved_allow_add(st_MEDIA_UNSAVED_ALLOW *a, en_MEDIA_UNSAVED_KIND kind, int index, uint32_t generation)
{
    if (!a || !media_unsaved_slot_valid(kind, index)) return;
    a->mask[kind] |= 1u << index;
    a->gen[kind][index] = generation;
}


bool media_unsaved_allow_current(const st_MEDIA_UNSAVED_ALLOW *a, en_MEDIA_UNSAVED_KIND *kind, int *index)
{
    if (!a) return true;
    for (int k = MEDIA_UNSAVED_KIND_NONE + 1; k < MEDIA_UNSAVED_KIND_COUNT; k++) {
        for (int i = 0; i < MEDIA_UNSAVED_INDEX_COUNT; i++) {
            if (!(a->mask[k] & (1u << i))) continue;
            if (a->gen[k][i] == media_unsaved_generation((en_MEDIA_UNSAVED_KIND) k, i)) continue;
            if (kind) *kind = (en_MEDIA_UNSAVED_KIND) k;
            if (index) *index = i;
            return false;
        }
    }
    return true;
}


bool media_unsaved_allow_any(const st_MEDIA_UNSAVED_ALLOW *a)
{
    if (!a) return false;
    for (int k = 0; k < MEDIA_UNSAVED_KIND_COUNT; k++)
        if (a->mask[k]) return true;
    return false;
}


void media_unsaved_overwrite_begin(const st_MEDIA_UNSAVED_ALLOW *allow)
{
    if (allow) s_overwrite = *allow;
    else memset(&s_overwrite, 0, sizeof(s_overwrite));
}


void media_unsaved_overwrite_end(void)
{
    memset(&s_overwrite, 0, sizeof(s_overwrite));
}


bool media_unsaved_overwrite_allowed(en_MEDIA_UNSAVED_KIND kind, int index)
{
    return media_unsaved_slot_valid(kind, index) && (s_overwrite.mask[kind] & (1u << index))
           && s_overwrite.gen[kind][index] == media_unsaved_generation(kind, index);
}


bool media_unsaved_discard_failed(en_MEDIA_UNSAVED_KIND kind, int index, const char *path)
{
    if (!s_discarding) return false;
    if ((unsigned) kind >= MEDIA_UNSAVED_KIND_COUNT || kind == MEDIA_UNSAVED_KIND_NONE) return false;
    if (index < 0 || index > 30) return false;
    /* zahodit smí jen médium, které uživatel viděl (dialog) nebo které MCP příkaz zavírá,
     * a jen v tom vložení, pro které souhlas platí (zásah mezitím médium nevyměnil) */
    if (!(s_allow.mask[kind] & (1u << index))) return false;
    if (s_allow.gen[kind][index] != media_unsaved_generation(kind, index)) return false;
    if (!(s_discarded[kind] & media_unsaved_bit(index))) {
        s_discarded[kind] |= media_unsaved_bit(index);
        if (s_list_count < MEDIA_UNSAVED_DISCARD_MAX) {
            st_MEDIA_UNSAVED_DISCARDED *d = &s_list[s_list_count++];
            st_MEDIA_UNSAVED_ERROR e;
            (void) media_unsaved_last(&e);
            d->kind = kind;
            d->index = index;
            g_strlcpy(d->path, path ? path : "", sizeof(d->path));
            g_strlcpy(d->reason, e.valid ? e.reason : "", sizeof(d->reason));
        }
    }
    return true;
}


void media_unsaved_discard_clear_updated(en_MEDIA_UNSAVED_KIND kind, int index, int *updated)
{
    if (!updated) return;
    if (s_discarding && *updated && media_unsaved_slot_valid(kind, index)) {
        if (s_cleared_count < MEDIA_UNSAVED_DISCARD_MAX) {
            st_MEDIA_UNSAVED_CLEARED *c = &s_cleared[s_cleared_count++];
            c->kind = kind;
            c->index = index;
            c->generation = media_unsaved_generation(kind, index);
            c->updated = updated;
        } else {
            /* XXX nemá nastat (víc médií než MEDIA_UNSAVED_DISCARD_MAX v jednom zásahu) */
            fprintf(stderr, "media_unsaved: too many discarded media in one request, the flag of medium %d is not restored if the request fails\n", index);
        }
    }
    *updated = 0;
}


bool media_unsaved_discarded(en_MEDIA_UNSAVED_KIND kind, int index)
{
    if (!s_discarding || (unsigned) kind >= MEDIA_UNSAVED_KIND_COUNT) return false;
    return (s_discarded[kind] & media_unsaved_bit(index)) ? true : false;
}


char *media_unsaved_rescue_dir(void)
{
    if (!g_sdlapp || !g_sdlapp->paths || !g_sdlapp->paths->cfg_dir) return NULL;
    return sdlapp_paths_resolve_cfg(g_sdlapp->paths, MEDIA_UNSAVED_RESCUE_SUBDIR);
}
