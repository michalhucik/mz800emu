/**
 * @file media_exit_dialog.cpp
 * @brief Ukončení GUI s neuloženými obrazy FDD a Quick Disku (kontrakt v media_exit_dialog.h).
 */

#include <float.h>
#include <stdio.h>
#include <string.h>

#include <string>

#include <glib.h>
#include <glib/gstdio.h>

// Lokalizace
#include "i18n.h"

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "ui-imgui/imgui_modal.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/devices/media_exit_dialog.h"

#include "baseui/baseui_filechooser.h"
#include "main.h" /* g_sdlapp, sdlapp_quit() */
#include "libs/sdlapp/sdlapp.h"

extern "C" {
#include "media_exit.h"
#include "emulator.h"
#include "replay.h"
}


/** @brief ID popupu dialogu nezávislé na překladu titulku. */
#define MEDIA_EXIT_POPUP_ID "###media_exit"
/** @brief ID popupu čekání na přípravu. */
#define MEDIA_EXIT_WAIT_POPUP_ID "###media_exit_wait"
/** @brief Šířka textu dialogu v logických px (zalomení nezávisí na délce cesty). */
#define MEDIA_EXIT_TEXT_W 520.0f
/** @brief Rezerva výšky pro titulek, tlačítka a oddělovače: počet výšek rámečku (GetFrameHeight()). */
#define MXD_RESERVED_FRAMES 5.0f
/** @brief Rezerva výšky pro úvodní text a hlášku patičky: počet řádků textu. */
#define MXD_RESERVED_LINES 4.0f
/**
 * @brief Jak dlouho (µs) nejvýš čekat na vyřízení zastavení přehrávání (replay_request_stop()).
 *
 * Emu vlákno vyřizuje požadavky přehrávání na hranici snímku i v pauze;
 * bez odpovědi (zaseknuté emu vlákno) se čekání ukončí jako neúspěch.
 */
#define MXD_REPLAY_STOP_TIMEOUT_US (10 * G_USEC_PER_SEC)

/** @brief Volba tlačítka z příkazu GUI testu nebo testu bez okna (hodnoty jako en_MEDIA_EXIT_TEST_PICK). */
enum {
    MXD_PICK_NONE = 0, /**< Nic. */
    MXD_PICK_CANCEL,   /**< Cancel quit. */
    MXD_PICK_RETRY,    /**< Retry. */
    MXD_PICK_QUIT,     /**< Quit anyway / Quit. */
    MXD_PICK_OVERWRITE, /**< Overwrite the file u položky, jejíž soubor změnil jiný program. */
    MXD_PICK_SAVE_AS   /**< Save as... u položky. */
};
#ifdef MZTEST_HEADLESS
static_assert((int)MEDIA_EXIT_TEST_PICK_SAVE_AS == (int)MXD_PICK_SAVE_AS, "test picks match MXD_PICK_*");
static_assert((int)MEDIA_EXIT_TEST_PICK_CANCEL == (int)MXD_PICK_CANCEL, "test picks match MXD_PICK_*");
#endif

/** @brief Stav toku ukončení. */
typedef enum en_MXD_STATE {
    MXD_IDLE = 0,       /**< Ukončení neběží. */
    MXD_WAIT_REPORT,    /**< Čeká se na výsledek přípravy (s_seq). */
    MXD_WAIT_REPLAY,    /**< Příprava odmítnuta kvůli přehrávání; čeká se na jeho zastavení (s_replay_seq). */
    MXD_REPLAY_FAILED,  /**< Zastavení přehrávání nedopadlo; modál s chybou nabízí Retry a Cancel quit. */
    MXD_DIALOG,         /**< Dialog s položkami. */
    MXD_CHOOSER,        /**< Otevřený souborový dialog Save as (popup dialogu zavřený). */
    MXD_WAIT_SAVE_AS,   /**< Čeká se na výsledek uložení jinam (s_save_seq). */
    MXD_QUITTING        /**< sdlapp_quit() zavolán; další zavření nic nedělá. */
} en_MXD_STATE;

/**
 * @brief Médium vyřízené uložením jinam ("Save as...").
 * @invariant `path` je ukončené nulou; platí jen pro tutéž generaci vložení.
 */
typedef struct st_MXD_SAVED {
    en_MEDIA_UNSAVED_KIND kind;               /**< Médium. */
    int index;                                /**< Číslo média. */
    uint32_t generation;                      /**< Generace vložení, pro kterou se uložilo. */
    char path[MEDIA_UNSAVED_PATH_MAX];        /**< Soubor, do kterého se obraz uložil. */
} st_MXD_SAVED;

/** @brief Stav toku (jen UI vlákno). */
static en_MXD_STATE s_state = MXD_IDLE;
/** @brief Pořadové číslo čekajícího požadavku přípravy. */
static uint32_t s_seq = 0;
/** @brief Začátek čekání na výsledek přípravy (g_get_monotonic_time()). */
static gint64 s_wait_since = 0;
/** @brief true = popup čekání je otevřený. */
static bool s_wait_open = false;
/** @brief Výsledek ukázaný dialogem (poslední příprava s neuloženými médii). */
static st_MEDIA_EXIT_REPORT s_report;
/** @brief Média vyřízená uložením jinam (nejvýš jedno na položku výsledku). */
static st_MXD_SAVED s_saved[MEDIA_EXIT_ITEMS_MAX];
/** @brief Počet platných záznamů v s_saved. */
static int s_saved_count = 0;
/** @brief Poslední chyba "Save as" po položkách výsledku ("" = žádná). */
static char s_item_error[MEDIA_EXIT_ITEMS_MAX][MEDIA_UNSAVED_REASON_MAX];
/** @brief Položka, kterou ukládá Save as (MXD_CHOOSER, MXD_WAIT_SAVE_AS). */
static int s_save_item = -1;
/** @brief Položka, ke které podokno položek posune při příštím kreslení (výsledek Save as), -1 = žádná. */
static int s_scroll_item = -1;
/** @brief Pořadové číslo čekajícího zásahu Save as. */
static uint32_t s_save_seq = 0;
/** @brief Pořadové číslo požadavku zastavení přehrávání (replay_request_stop()), 0 = žádný. */
static uint32_t s_replay_seq = 0;
/** @brief Proč zastavení přehrávání nedopadlo (anglicky, z modulu replay; MXD_REPLAY_FAILED). */
static char s_replay_error[REPLAY_STATUS_TEXT_MAX];
/** @brief true = popup dialogu je otevřený. */
static bool s_dialog_open = false;
/**
 * @brief Snímky, po které se dialog ještě vnuceně centruje (UI_MODAL_RECENTER_FRAMES po otevření).
 *
 * Modál s automatickou velikostí má v prvním snímku jinou výšku než ustálený
 * (zalomené cesty, podokno položek); poloha jen při objevení by ho nechala
 * přetékat přes spodní okraj okna.
 */
static int s_center_frames = 0;
#ifdef MZ800EMU_TEST_HOOKS
/** @brief Soubor příkazu GUI testů (MEDIA_EXIT_DIALOG_TEST_ENV), NULL = vypnuto. */
static char *s_cmd_file = NULL;
/** @brief true = proměnná MEDIA_EXIT_DIALOG_TEST_ENV už přečtena. */
static bool s_cmd_file_read = false;
#endif

#ifdef MZTEST_HEADLESS
/** @brief [test] Volba pro příští kreslení dialogu. */
static en_MEDIA_EXIT_TEST_PICK s_test_pick = MEDIA_EXIT_TEST_PICK_NONE;
/** @brief [test] Položka volby Save as. */
static int s_test_pick_item = 0;
/** @brief [test] Počet volání sdlapp_quit(). */
static int s_test_quits = 0;
/** @brief [test] Popisek tlačítka konečné volby z posledního kreslení. */
static std::string s_test_quit_label;
/** @brief [test] true = souborový dialog Save as je "otevřený". */
static bool s_test_chooser_open = false;
/** @brief [test] Náhrada emulator_is_initialized() (imgui_media_exit_test_set_running()). */
static bool s_test_running = false;
#endif


/**
 * @brief Běží už smyčka emulace (média jsou vložená a mohou mít změny)?
 * @return emulator_is_initialized(); v testu bez okna volba imgui_media_exit_test_set_running().
 */
static bool mxd_emulator_running(void)
{
#ifdef MZTEST_HEADLESS
    return s_test_running;
#else
    return emulator_is_initialized();
#endif
}


/** @brief Ukončí aplikaci (sdlapp_quit()) a přejde do stavu MXD_QUITTING. */
static void mxd_quit_now(void)
{
    s_state = MXD_QUITTING;
#ifdef MZTEST_HEADLESS
    s_test_quits++;
#endif
    sdlapp_quit(g_sdlapp);
}


/** @brief Zapomene výsledek, vyřízená média a chyby (nový tok nebo zrušení). */
static void mxd_forget(void)
{
    memset(&s_report, 0, sizeof(s_report));
    s_saved_count = 0;
    memset(s_item_error, 0, sizeof(s_item_error));
    s_save_item = -1;
    s_scroll_item = -1;
}


/**
 * @brief Zařadí přípravu a začne na ni čekat.
 *
 * Odmítne-li fronta zásah (`seq` 0; dnes jen bez funkce zásahu), aplikace
 * skončí hned jako před E2c: média uloží úklid (media_exit_at_exit()), při
 * chybě kód 5. Bez toho by se okno nedalo zavřít.
 *
 * @param overwrite Položka, jejíž soubor změněný jiným programem smí příprava
 *                  přepsat ("Overwrite the file"); NULL = žádná.
 */
static void mxd_request(const st_MEDIA_EXIT_ITEM *overwrite)
{
    s_seq = overwrite ? media_exit_request_overwrite(overwrite->kind, overwrite->index, overwrite->generation)
                      : media_exit_request();
    s_wait_since = g_get_monotonic_time();
    s_state = MXD_WAIT_REPORT;
    if (s_seq == 0)
    {
        fprintf(stderr, "[EXIT] the media could not be prepared before quitting; the exit cleanup saves them\n");
        mxd_quit_now();
    };
}


/**
 * @brief Požádá o zastavení přehrávání záznamu a začne čekat na návrat hostitelských médií.
 *
 * Volá přímo replay_request_stop() (ne imgui_replay_stop_play()), aby tok
 * znal pořadové číslo požadavku a poznal, že vyřízení přehrávání
 * nezastavilo (stav MXD_REPLAY_FAILED místo nekonečného čekání).
 */
static void mxd_stop_replay(void)
{
    s_replay_seq = replay_request_stop();
    s_replay_error[0] = 0;
    s_state = MXD_WAIT_REPLAY;
    s_wait_since = g_get_monotonic_time();
}


bool imgui_media_exit_active(void)
{
    return s_state != MXD_IDLE;
}


bool imgui_media_exit_quit_requested(void)
{
    /* opakované zavření: pokračuje týž požadavek (dialog, příprava) */
    if (s_state != MXD_IDLE)
        return false;
    /* emulace ještě neběží: média ještě nikdo nezměnil, úklid případně uloží */
    if (!mxd_emulator_running())
        return true;
    const bool playing = (g_atomic_int_get(&g_replay_mode) == REPLAY_MODE_PLAYING);
    if (!playing && !media_exit_has_unsaved())
        return true;
    mxd_forget();
    if (playing)
    {
        /* hostitelská média se vrátí až po zastavení přehrávání */
        mxd_stop_replay();
        return false;
    };
    mxd_request(NULL);
    return false;
}


void imgui_media_exit_quit(void)
{
    if (imgui_media_exit_quit_requested())
        mxd_quit_now();
}


/**
 * @brief Přeložené jméno média pro nadpis položky.
 * @param kind Médium. @param index Číslo média.
 * @return Jméno (statický buffer, platí do dalšího volání).
 */
static const char *mxd_medium_name(en_MEDIA_UNSAVED_KIND kind, int index)
{
    static char buf[64];
    if (kind == MEDIA_UNSAVED_KIND_QD)
        snprintf(buf, sizeof(buf), "%s", _("Quick Disk"));
    else
        snprintf(buf, sizeof(buf), _("Floppy drive FDD %d"), index);
    return buf;
}


/**
 * @brief Cesta, do které se položka uložila (Save as), nebo NULL.
 * @param it Položka výsledku.
 * @return Cesta (platí do změny s_saved), NULL = nevyřízená.
 */
static const char *mxd_saved_path(const st_MEDIA_EXIT_ITEM *it)
{
    for (int i = 0; i < s_saved_count; i++)
    {
        const st_MXD_SAVED *s = &s_saved[i];
        if (s->kind == it->kind && s->index == it->index && s->generation == it->generation)
            return s->path;
    };
    return NULL;
}


/**
 * @brief Zapamatuje si médium vyřízené uložením jinam (nahradí dřívější záznam téhož média).
 * @param r Úspěšný výsledek Save as.
 */
static void mxd_saved_add(const st_MEDIA_EXIT_SAVE_AS *r)
{
    int slot = -1;
    for (int i = 0; i < s_saved_count; i++)
        if (s_saved[i].kind == r->kind && s_saved[i].index == r->index)
            slot = i;
    if (slot < 0)
    {
        if (s_saved_count >= MEDIA_EXIT_ITEMS_MAX)
            return;
        slot = s_saved_count++;
    };
    s_saved[slot].kind = r->kind;
    s_saved[slot].index = r->index;
    s_saved[slot].generation = r->generation;
    g_strlcpy(s_saved[slot].path, r->path, sizeof(s_saved[slot].path));
}


/** @brief Počet položek výsledku, které ještě nejsou vyřízené uložením jinam. */
static int mxd_unresolved(void)
{
    int n = 0;
    for (int i = 0; i < s_report.count; i++)
        if (!mxd_saved_path(&s_report.item[i]))
            n++;
    return n;
}


/**
 * @brief Přijme nový výsledek přípravy pro dialog.
 *
 * Chyby Save as se zapomenou (patří starému výsledku); vyřízená média
 * zůstanou, platí-li pro tutéž generaci vložení.
 *
 * @param r Výsledek s neuloženými médii.
 */
static void mxd_take_report(const st_MEDIA_EXIT_REPORT *r)
{
    s_report = *r;
    memset(s_item_error, 0, sizeof(s_item_error));
    s_state = MXD_DIALOG;
    fprintf(stderr, "[EXIT] the quit dialog shows %d disk image(s) that could not be saved\n", r->count);
}


/** @brief Cancel quit: zruší ukončení, emulace se vrátí do stavu před pauzou. */
static void mxd_cancel(void)
{
    (void)media_exit_cancel();
    fprintf(stderr, "[EXIT] quit cancelled; the media stay inserted\n");
    mxd_forget();
    s_state = MXD_IDLE;
}


/** @brief Quit anyway / Quit: konečné rozhodnutí pro ukázaná média a konec. */
static void mxd_quit_anyway(void)
{
    media_exit_set_final(&s_report);
    fprintf(stderr, "[EXIT] quit without saving chosen for %d disk image(s) (%d saved in other files)\n",
            s_report.count, s_report.count - mxd_unresolved());
    mxd_quit_now();
}


/**
 * @brief Zařadí uložení položky do souboru @p path (emu vlákno).
 * @param item Položka výsledku. @param path Cíl (UTF-8).
 */
static void mxd_submit_save_as(int item, const char *path)
{
    if (item < 0 || item >= s_report.count || !path || !path[0])
    {
        s_state = MXD_DIALOG;
        return;
    };
    const st_MEDIA_EXIT_ITEM *it = &s_report.item[item];
    s_save_item = item;
    s_item_error[item][0] = 0;
    s_save_seq = media_exit_request_save_as(it->kind, it->index, it->generation, path);
    s_state = MXD_WAIT_SAVE_AS;
}


/**
 * @brief Konec souborového dialogu Save as.
 * @param path Zvolená cesta (převezme ji, g_free), NULL = zrušeno.
 */
static void mxd_chooser_done(char *path)
{
    if (s_state != MXD_CHOOSER)
    {
        g_free(path);
        return;
    };
    if (!path || !path[0])
        s_state = MXD_DIALOG;
    else
        mxd_submit_save_as(s_save_item, path);
    g_free(path);
}


/**
 * @brief Callback souborového dialogu Save as (UI vlákno).
 * @param fch Dialog; callback ho uvolní.
 */
static void mxd_chooser_cb(baseui_fchooser_t *fch)
{
    char *path = NULL;
    if (fch && fch->state == BASEUI_FCHOOSER_STATE_CLOSED_OK)
    {
        path = fch->selected_filePathName;
        fch->selected_filePathName = NULL;
    };
    if (fch)
        baseui_filechooser_destroy(fch);
    mxd_chooser_done(path);
}


/**
 * @brief Otevře souborový dialog Save as pro položku (popup dialogu už je zavřený).
 *
 * Výchozí adresář = adresář originálu, navržené jméno `<jméno>-saved.<přípona>`,
 * filtr podle přípony originálu.
 *
 * @param item Položka výsledku.
 */
static void mxd_open_chooser(int item)
{
    const st_MEDIA_EXIT_ITEM *it = &s_report.item[item];
    s_save_item = item;
    s_state = MXD_CHOOSER;
#ifdef MZTEST_HEADLESS
    s_test_chooser_open = true;
    return;
#endif
    gchar *dir = it->path[0] ? g_path_get_dirname(it->path) : NULL;
    gchar *base = it->path[0] ? g_path_get_basename(it->path) : g_strdup(it->kind == MEDIA_UNSAVED_KIND_QD ? "qdisk.mzq" : "disk.dsk");
    const char *dot = strrchr(base, '.');
    gchar *stem = dot ? g_strndup(base, (gsize)(dot - base)) : g_strdup(base);
    const char *ext = dot ? dot : (it->kind == MEDIA_UNSAVED_KIND_QD ? ".mzq" : ".dsk");
    gchar *name = g_strconcat(stem, "-saved", ext, NULL);
    gchar *title = g_strdup_printf("%s - %s", _("Save the image as"), mxd_medium_name(it->kind, it->index));
    baseui_fchooser_t *fch = baseui_filechooser_save_file(it->kind == MEDIA_UNSAVED_KIND_QD ? BASEUI_FCHOOSER_CAT_QDISK
                                                                                             : BASEUI_FCHOOSER_CAT_DSK,
                                                          title, ext, dir, name, NULL, mxd_chooser_cb, NULL);
    if (!fch)
    {
        fprintf(stderr, "%s(%d): filechooser error\n", __FILE__, __LINE__);
        s_state = MXD_DIALOG;
    };
    g_free(title);
    g_free(name);
    g_free(stem);
    g_free(base);
    g_free(dir);
}


/**
 * @brief Příkaz GUI testu ze souboru MEDIA_EXIT_DIALOG_TEST_ENV (jen při otevřeném dialogu).
 *
 * Jen v buildu s definicí MZ800EMU_TEST_HOOKS (volba CMake MZ_TEST_HOOKS);
 * bez ní proměnnou nečte a vždy vrátí false (distribuce za uživatele nevolí).
 *
 * @param pick Výstup: tlačítko (MXD_PICK_*, MXD_PICK_NONE = nic).
 * @param item Výstup: položka pro saveas.
 * @param path Výstup: cesta pro saveas (g_free volajícího, NULL u jiných příkazů).
 * @return true = příkaz přečten (soubor smazán).
 */
static bool mxd_read_command(int *pick, int *item, char **path)
{
#ifndef MZ800EMU_TEST_HOOKS
    /* Build bez testovacích háčků (distribuce): proměnnou nečíst, nic nevolit. */
    (void)pick;
    (void)item;
    (void)path;
    return false;
#else
    if (!s_cmd_file_read)
    {
        s_cmd_file_read = true;
        const char *v = g_getenv(MEDIA_EXIT_DIALOG_TEST_ENV);
        if (v && v[0])
            s_cmd_file = g_strdup(v);
    };
    if (!s_cmd_file || !g_file_test(s_cmd_file, G_FILE_TEST_EXISTS))
        return false;
    gchar *text = NULL;
    if (!g_file_get_contents(s_cmd_file, &text, NULL, NULL))
        return false;
    (void)g_unlink(s_cmd_file);
    *pick = 0;
    *item = 0;
    *path = NULL;
    g_strstrip(text);
    gchar *nl = strpbrk(text, "\r\n");
    if (nl)
        *nl = 0;
    if (0 == strcmp(text, "cancel"))
        *pick = MXD_PICK_CANCEL;
    else if (0 == strcmp(text, "retry"))
        *pick = MXD_PICK_RETRY;
    else if (0 == strcmp(text, "quit"))
        *pick = MXD_PICK_QUIT;
    else if (0 == strncmp(text, "saveas ", 7))
    {
        char *p = text + 7;
        char *end = NULL;
        long n = strtol(p, &end, 10);
        if (end && end != p && *end == ' ' && end[1])
        {
            *pick = MXD_PICK_SAVE_AS;
            *item = (int)n;
            *path = g_strdup(end + 1);
        };
    };
    fprintf(stderr, "[EXIT] test command '%s'%s\n", text, *pick ? "" : " ignored");
    g_free(text);
    return *pick != 0;
#endif
}


/**
 * @brief Řádek formuláře s cestou neproporcionálním písmem (zalomenou na šířku sloupce).
 * @param label Popisek řádku. @param path Cesta. @param col Barva textu (token UI_COL_*), 0 = výchozí.
 */
static void mxd_path_row(const char *label, const char *path, ImU32 col)
{
    ui_form_row(label);
    UiMonoFontScope mono;
    if (col)
        ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ui_form_control_width());
    ImGui::TextUnformatted((path && path[0]) ? path : "-");
    ImGui::PopTextWrapPos();
    if (col)
        ImGui::PopStyleColor();
}


/**
 * @brief Řádek formuláře se zalomeným textem.
 * @param label Popisek řádku (NULL = řádek bez popisku). @param text Text. @param col Barva (0 = výchozí).
 */
static void mxd_text_row(const char *label, const char *text, ImU32 col)
{
    if (label)
        ui_form_row(label);
    else
        ui_form_row_nolabel();
    if (col)
        ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ui_form_control_width());
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    if (col)
        ImGui::PopStyleColor();
}


/**
 * @brief Nakreslí jednu položku (médium) jako oddíl formuláře.
 * @param i Index položky.
 * @param labels Popisky formuláře (File, Error, Data, Recovery copy, Saved as).
 * @return MXD_PICK_SAVE_AS nebo MXD_PICK_OVERWRITE = stisknuté tlačítko položky, MXD_PICK_NONE = nic.
 */
static int mxd_draw_item(int i, const char *const *labels)
{
    const st_MEDIA_EXIT_ITEM *it = &s_report.item[i];
    const char *saved = mxd_saved_path(it);
    int pick = MXD_PICK_NONE;
    ui_form_section(mxd_medium_name(it->kind, it->index));
    mxd_path_row(labels[0], it->path, 0);
    mxd_text_row(labels[1], it->reason[0] ? it->reason : _("Unknown error"), 0);
    if (saved)
    {
        mxd_text_row(labels[2], _("The current image was saved to the file below. Open this file next time."),
                     UI_COL_GREEN_TEXT);
        mxd_path_row(labels[4], saved, UI_COL_GREEN_TEXT);
    }
    else
    {
        switch (it->data)
        {
            case MEDIA_EXIT_DATA_RESCUED:
                mxd_text_row(labels[2], it->file_changed
                                            ? _("The current image is complete in the recovery copy below. "
                                                "The original file holds what was written to it in the meantime.")
                                            : _("The current image is complete in the recovery copy below. "
                                                "Open the copy next time: the original file may be incomplete."), 0);
                break;
            case MEDIA_EXIT_DATA_OLDER_COPY:
                mxd_text_row(labels[2], _("The current data could not be saved anywhere. The recovery copy below "
                                          "holds an older state from an earlier failed save."), UI_COL_AMBER);
                break;
            case MEDIA_EXIT_DATA_LOST:
            default:
                mxd_text_row(labels[2], _("The current data could not be saved anywhere and no copy exists."),
                             UI_COL_RED_TEXT);
                break;
        };
    };
    if (it->rescue[0])
        mxd_path_row(labels[3], it->rescue, 0);
    if (s_item_error[i][0])
    {
        char msg[MEDIA_UNSAVED_REASON_MAX + 64];
        snprintf(msg, sizeof(msg), _("Save as failed: %s"), s_item_error[i]);
        mxd_text_row(NULL, msg, UI_COL_RED_TEXT);
    };
    if (!saved)
    {
        ui_form_row_nolabel();
        ImGui::PushID(i);
        if (ui_button(_L("Save as..."), UI_BUTTON_DEFAULT))
            pick = MXD_PICK_SAVE_AS;
        if (it->file_changed)
        {
            ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
            if (ui_button(_L("Overwrite the file"), UI_BUTTON_DANGER))
                pick = MXD_PICK_OVERWRITE;
        };
        ImGui::PopID();
    };
    if (i == s_scroll_item)
    {
        /* výsledek Save as u položky mimo viditelnou část podokna: ukázat ho */
        ImGui::SetScrollHereY(1.0f);
        s_scroll_item = -1;
    };
    return pick;
}


/**
 * @brief Nakreslí modál čekání (příprava, zastavení přehrávání, Save as, chyba zastavení).
 *
 * Ve stavu MXD_REPLAY_FAILED ukáže chybu zastavení přehrávání s tlačítky
 * Retry (znovu zastavit, pak příprava) a Cancel quit; v ostatních stavech
 * jen text a Cancel quit (ukončení se zruší, rozběhnutý zásah doběhne,
 * jeho výsledek se zahodí). Esc = Cancel quit.
 *
 * @param text Přeložený text modálu (při MXD_REPLAY_FAILED se nepoužije).
 * @post Po Cancel quit je stav MXD_IDLE (mxd_cancel()), po Retry MXD_WAIT_REPLAY nebo MXD_WAIT_REPORT.
 */
static void mxd_draw_wait(const char *text)
{
    if (!imgui_modal_open_when_free(MEDIA_EXIT_WAIT_POPUP_ID))
        return;
    s_wait_open = true;
    char title[128];
    snprintf(title, sizeof(title), "%s%s", _("Quitting"), MEDIA_EXIT_WAIT_POPUP_ID);
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(title, NULL, ImGuiWindowFlags_AlwaysAutoResize))
    {
        s_wait_open = false;
        return;
    };
    const bool failed = (s_state == MXD_REPLAY_FAILED);
    const float text_w = ui_px(MEDIA_EXIT_TEXT_W);
    bool do_cancel = false, do_retry = false;
    const char *l_cancel = _L("Cancel quit");
    if (failed)
    {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + text_w);
        ImGui::TextUnformatted(_("The replay playback could not be stopped, so the emulator cannot save the disk "
                                 "images and quit yet."));
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(text_w, 0.0f));
        const char *l_retry = _L("Retry");
        const char *footer[2] = {l_cancel, l_retry};
        ui_dialog_footer_begin_error(s_replay_error, footer, 2);
        do_cancel = ui_dialog_footer_button(l_cancel, UI_BUTTON_DEFAULT);
        do_retry = ui_dialog_footer_button(l_retry, UI_BUTTON_PRIMARY);
        ImGui::SetItemDefaultFocus();
        ui_dialog_footer_end();
    }
    else
    {
        ImGui::TextUnformatted(text);
        const char *footer[1] = {l_cancel};
        ui_dialog_footer_begin(NULL, footer, 1);
        do_cancel = ui_dialog_footer_button(l_cancel, UI_BUTTON_DEFAULT);
        ui_dialog_footer_end();
    };
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        do_cancel = true;
#ifdef MZTEST_HEADLESS
    if (s_test_pick == MEDIA_EXIT_TEST_PICK_CANCEL)
        do_cancel = true;
    else if (failed && s_test_pick == MEDIA_EXIT_TEST_PICK_RETRY)
        do_retry = true;
    if (do_cancel || do_retry)
        s_test_pick = MEDIA_EXIT_TEST_PICK_NONE;
#endif
    if (do_cancel || do_retry)
    {
        ImGui::CloseCurrentPopup();
        ui_modal_consume_keys();
        s_wait_open = false;
    };
    ImGui::EndPopup();
    if (do_cancel)
        mxd_cancel();
    else if (do_retry && g_atomic_int_get(&g_replay_mode) == REPLAY_MODE_PLAYING)
        mxd_stop_replay();
    else if (do_retry)
        mxd_request(NULL);
}


/** @brief Zavře modál čekání, je-li otevřený. */
static void mxd_close_wait(void)
{
    if (!s_wait_open)
        return;
    s_wait_open = false;
    char title[128];
    snprintf(title, sizeof(title), "%s%s", _("Quitting"), MEDIA_EXIT_WAIT_POPUP_ID);
    if (ImGui::BeginPopupModal(title, NULL, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    };
}


/**
 * @brief Čekání na zastavení přehrávání (MXD_WAIT_REPLAY): pokračování, chyba, nebo modál.
 *
 * Přehrávání skončilo (g_replay_mode není PLAYING): zařadí přípravu
 * (mxd_request()).
 * Požadavek zastavení je vyřízený (st_REPLAY_STATUS::request_done), ale
 * přehrávání běží dál (např. "nothing to stop", nebo ho mezitím spustil
 * jiný požadavek), nebo bez odpovědi do MXD_REPLAY_STOP_TIMEOUT_US: stav
 * MXD_REPLAY_FAILED s důvodem a řádkem `[EXIT]` na stderr. Jinak modál
 * čekání s Cancel quit.
 */
static void mxd_wait_replay(void)
{
    if (g_atomic_int_get(&g_replay_mode) != REPLAY_MODE_PLAYING)
    {
        mxd_request(NULL);
        /* otevřený modál kreslit dál (jinak by do příštího snímku zmizel) */
        if (s_state == MXD_WAIT_REPORT && s_wait_open)
            mxd_draw_wait(_("Saving disk images..."));
        return;
    };
    st_REPLAY_STATUS *st = g_new0(st_REPLAY_STATUS, 1);
    replay_get_status(st);
    const bool handled = (s_replay_seq != 0) && (st->request_done >= s_replay_seq);
    if (handled)
    {
        g_strlcpy(s_replay_error,
                  (!st->request_ok && st->request_message[0]) ? st->request_message
                                                               : "the playback is still running",
                  sizeof(s_replay_error));
    }
    else if (g_get_monotonic_time() - s_wait_since >= MXD_REPLAY_STOP_TIMEOUT_US)
    {
        g_strlcpy(s_replay_error, "the emulator did not answer the request to stop the playback",
                  sizeof(s_replay_error));
    };
    g_free(st);
    if (s_replay_error[0])
    {
        s_state = MXD_REPLAY_FAILED;
        fprintf(stderr, "[EXIT] the replay playback could not be stopped (%s); quit postponed, retry or cancel\n",
                s_replay_error);
    };
    mxd_draw_wait(_("Stopping replay playback..."));
}


/** @brief Nakreslí dialog s položkami a vyřídí volbu uživatele. */
static void mxd_draw_dialog(void)
{
    if (!s_dialog_open)
        s_center_frames = UI_MODAL_RECENTER_FRAMES;
    if (!imgui_modal_open_when_free(MEDIA_EXIT_POPUP_ID))
        return;
    s_dialog_open = true;
    char title[128];
    snprintf(title, sizeof(title), "%s%s", _("Disk images not saved"), MEDIA_EXIT_POPUP_ID);
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), (s_center_frames > 0) ? ImGuiCond_Always : ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (s_center_frames > 0)
        s_center_frames--;
    if (!ImGui::BeginPopupModal(title, NULL, ImGuiWindowFlags_AlwaysAutoResize))
    {
        /* popup zavřel někdo jiný: příští snímek se otevře znovu (rozhodnutí trvá) */
        s_dialog_open = false;
        return;
    };
    const float text_w = ui_px(MEDIA_EXIT_TEXT_W);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + text_w);
    ImGui::TextUnformatted(_("The emulator could not save these disk images to their files. "
                             "Choose what to do before it quits."));
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(text_w, 0.0f));
    ui_gap(UI_ROW_GAP);

    const char *labels[5] = {_("File"), _("Error"), _("Data"), _("Recovery copy"), _("Saved as")};
    int save_as_item = -1;
    int overwrite_item = -1;
    /* Položky v podokně s výškou omezenou na výšku hlavního okna bez úvodu
     * a patičky: víc médií s dlouhými cestami by jinak dialog protáhlo přes
     * okraj okna (titulek a tlačítka mimo obraz); přebytek se posouvá. */
    const ImGuiStyle &st = ImGui::GetStyle();
    const float reserved = ImGui::GetFrameHeight() * MXD_RESERVED_FRAMES
                           + ImGui::GetTextLineHeightWithSpacing() * MXD_RESERVED_LINES + st.WindowPadding.y * 4.0f;
    const float max_h = ImMax(vp->WorkSize.y - reserved, ImGui::GetFrameHeightWithSpacing() * 4.0f);
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, max_h));
    if (ImGui::BeginChild("##media_exit_items", ImVec2(text_w + st.ScrollbarSize, 0.0f), ImGuiChildFlags_AutoResizeY))
    {
        if (ui_form_begin("media_exit", labels, 5))
        {
            for (int i = 0; i < s_report.count; i++)
            {
                const int item_pick = mxd_draw_item(i, labels);
                if (item_pick == MXD_PICK_SAVE_AS)
                    save_as_item = i;
                else if (item_pick == MXD_PICK_OVERWRITE)
                    overwrite_item = i;
            };
            ui_form_end();
        };
    };
    ImGui::EndChild();

    /* hláška nad tlačítky: co znamená konečná volba */
    const int unresolved = mxd_unresolved();
    bool lost = false;
    for (int i = 0; i < s_report.count; i++)
        if (!mxd_saved_path(&s_report.item[i]) && s_report.item[i].data != MEDIA_EXIT_DATA_RESCUED)
            lost = true;
    st_UI_FOOTER_MESSAGE msg;
    if (unresolved == 0)
    {
        msg.text = _("All images are saved in other files. Open those files next time.");
        msg.tone = UI_FOOTER_TONE_INFO;
    }
    else if (lost)
    {
        msg.text = _("Quit anyway loses the changes that have no complete copy.");
        msg.tone = UI_FOOTER_TONE_ERROR;
    }
    else
    {
        msg.text = _("Quit anyway keeps the recovery copies: open them next time instead of the original files.");
        msg.tone = UI_FOOTER_TONE_WARN;
    };

    /* patička (DESIGN 5.4): nevratná volba vlevo červeně bez Enteru, Cancel quit,
     * hlavní akce vpravo (Retry; po vyřízení všech médií Quit) s Enterem; Esc = Cancel quit */
    bool do_cancel = false, do_retry = false, do_quit = false;
    const char *l_cancel = _L("Cancel quit");
    if (unresolved > 0)
    {
        const char *l_quit = _L("Quit anyway");
        const char *l_retry = _L("Retry");
        const char *footer[3] = {l_quit, l_cancel, l_retry};
        ui_dialog_footer_begin_messages(&msg, 1, footer, 3);
        do_quit = ui_dialog_footer_button_ex(l_quit, UI_BUTTON_DANGER, false);
        do_cancel = ui_dialog_footer_button(l_cancel, UI_BUTTON_DEFAULT);
        do_retry = ui_dialog_footer_button(l_retry, UI_BUTTON_PRIMARY);
        ImGui::SetItemDefaultFocus();
        ui_dialog_footer_end();
#ifdef MZTEST_HEADLESS
        s_test_quit_label = l_quit;
#endif
    }
    else
    {
        const char *l_quit = _L("Quit");
        const char *footer[2] = {l_cancel, l_quit};
        ui_dialog_footer_begin_messages(&msg, 1, footer, 2);
        do_cancel = ui_dialog_footer_button(l_cancel, UI_BUTTON_DEFAULT);
        do_quit = ui_dialog_footer_button(l_quit, UI_BUTTON_PRIMARY);
        ImGui::SetItemDefaultFocus();
        ui_dialog_footer_end();
#ifdef MZTEST_HEADLESS
        s_test_quit_label = l_quit;
#endif
    };
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        do_cancel = true;

    /* příkaz GUI testu (soubor), nebo volba testu bez okna */
    int pick = 0, pick_item = 0;
    char *pick_path = NULL;
    (void)mxd_read_command(&pick, &pick_item, &pick_path);
#ifdef MZTEST_HEADLESS
    if (s_test_pick != MEDIA_EXIT_TEST_PICK_NONE)
    {
        pick = (int)s_test_pick;
        pick_item = s_test_pick_item;
        s_test_pick = MEDIA_EXIT_TEST_PICK_NONE;
    };
#endif
    if (pick == MXD_PICK_CANCEL)
        do_cancel = true;
    else if (pick == MXD_PICK_RETRY)
        do_retry = true;
    else if (pick == MXD_PICK_QUIT)
        do_quit = true;
    else if (pick == MXD_PICK_SAVE_AS && pick_item >= 0 && pick_item < s_report.count)
        save_as_item = pick_item;
    else if (pick == MXD_PICK_OVERWRITE && pick_item >= 0 && pick_item < s_report.count
             && s_report.item[pick_item].file_changed)
        overwrite_item = pick_item;

    bool close = true;
    if (do_cancel)
        mxd_cancel();
    else if (do_quit)
        mxd_quit_anyway();
    else if (do_retry)
        mxd_request(NULL);
    else if (overwrite_item >= 0)
        mxd_request(&s_report.item[overwrite_item]);
    else if (save_as_item >= 0 && pick_path)
        mxd_submit_save_as(save_as_item, pick_path);
    else if (save_as_item >= 0)
        mxd_open_chooser(save_as_item);
    else
        close = false;
    g_free(pick_path);
    if (close)
    {
        ImGui::CloseCurrentPopup();
        ui_modal_consume_keys();
        s_dialog_open = false;
    };
    ImGui::EndPopup();
}


void imgui_media_exit_dialog(void)
{
    switch (s_state)
    {
        case MXD_IDLE:
        case MXD_QUITTING:
        case MXD_CHOOSER:
            return;
        case MXD_WAIT_REPLAY:
            mxd_wait_replay();
            return;
        case MXD_REPLAY_FAILED:
            mxd_draw_wait(NULL);
            return;
        case MXD_WAIT_SAVE_AS:
        {
            st_MEDIA_EXIT_SAVE_AS r;
            if (media_exit_take_save_as(&r) && r.seq == s_save_seq)
            {
                mxd_close_wait();
                if (r.ok)
                    mxd_saved_add(&r);
                else if (s_save_item >= 0 && s_save_item < MEDIA_EXIT_ITEMS_MAX)
                    g_strlcpy(s_item_error[s_save_item], r.reason, sizeof(s_item_error[0]));
                s_scroll_item = s_save_item;
                s_save_item = -1;
                s_state = MXD_DIALOG;
            }
            else
            {
                mxd_draw_wait(_("Saving the disk image..."));
            };
            if (s_state != MXD_DIALOG)
                return;
            break;
        }
        case MXD_WAIT_REPORT:
        {
            st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
            const bool got = media_exit_take_report(r) && (r->seq == s_seq);
            if (got)
                mxd_close_wait();
            if (got && r->status == MEDIA_EXIT_STATUS_REJECTED_REPLAY)
            {
                /* přehrávání začalo mezi zavřením a přípravou: zastavit a znovu */
                mxd_stop_replay();
            }
            else if (got && r->count == 0)
            {
                mxd_quit_now();
            }
            else if (got)
            {
                mxd_take_report(r);
            }
            else if (s_wait_open || g_get_monotonic_time() - s_wait_since >= MEDIA_EXIT_DIALOG_WAIT_SHOW_US)
            {
                /* otevřený modál (z čekání na přehrávání) kreslit dál, jinak by zmizel */
                mxd_draw_wait(_("Saving disk images..."));
            };
            g_free(r);
            if (s_state != MXD_DIALOG)
                return;
            break;
        }
        case MXD_DIALOG:
            break;
    };
    mxd_draw_dialog();
}


#ifdef MZTEST_HEADLESS
void imgui_media_exit_test_pick(en_MEDIA_EXIT_TEST_PICK pick, int item)
{
    s_test_pick = pick;
    s_test_pick_item = item;
}


void imgui_media_exit_test_chooser_finish(const char *path)
{
    s_test_chooser_open = false;
    mxd_chooser_done(path ? g_strdup(path) : NULL);
}


bool imgui_media_exit_test_dialog_shown(void)
{
    return (s_state == MXD_DIALOG) && s_dialog_open;
}


int imgui_media_exit_test_quit_count(void)
{
    return s_test_quits;
}


int imgui_media_exit_test_item_count(void)
{
    return (s_state == MXD_IDLE) ? 0 : s_report.count;
}


const char *imgui_media_exit_test_saved_as(int item)
{
    if (item < 0 || item >= s_report.count)
        return "";
    const char *p = mxd_saved_path(&s_report.item[item]);
    return p ? p : "";
}


const char *imgui_media_exit_test_item_error(int item)
{
    if (item < 0 || item >= MEDIA_EXIT_ITEMS_MAX)
        return "";
    return s_item_error[item];
}


const char *imgui_media_exit_test_quit_label(void)
{
    return s_test_quit_label.c_str();
}


void imgui_media_exit_test_set_running(bool running)
{
    s_test_running = running;
}


bool imgui_media_exit_test_waiting(void)
{
    return s_wait_open;
}


const char *imgui_media_exit_test_replay_error(void)
{
    return s_replay_error;
}


void imgui_media_exit_test_reset(void)
{
    mxd_forget();
    s_replay_seq = 0;
    s_replay_error[0] = 0;
    s_state = MXD_IDLE;
    s_seq = 0;
    s_save_seq = 0;
    s_dialog_open = false;
    s_wait_open = false;
    s_test_pick = MEDIA_EXIT_TEST_PICK_NONE;
    s_test_chooser_open = false;
    s_test_quits = 0;
}
#endif
