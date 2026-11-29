/**
 * @file qdisk_window.cpp
 * @brief Debugger: okno stavu Quick Disku (QDisk State).
 *
 * Živý pohled na stav emulovaného řadiče SIO a mechaniky Quick Disku,
 * obnovovaný každý snímek:
 *  - pás "Drive status": stavové slovo mechaniky (čtyři bity QDSTS_*),
 *    ve štítku režim (Image / Virtual / Unicard) a připojení;
 *  - vlevo porovnávací tabulka registrů SIO WR0 až WR7 a RR0 až RR2 pro
 *    kanály A a B a ukazatele vybraného registru obou kanálů;
 *  - vpravo tabulka "Drive / Storage" (soubor, poloha hlavy, režim
 *    ukládání, ochrana proti zápisu, stav ovladače obrazu) a v režimu
 *    VIRTUAL oddíl "Virtual mode".
 *
 * Bity registrů SIO okno nepojmenovává (buňky bez popisků): rozložení bitů
 * v kódu jádra pojmenované není.
 *
 * Stav se čte pod zámkem stavu zařízení (device_state_lock(); stejný zámek
 * bere okno přepnutí režimu ukládání v main_window.cpp): pod zámkem se jen
 * zkopírují skaláry a řetězce do místní struktury, kreslí se až po
 * odemknutí. Okno nic nezapisuje; z jádra volá jen čtecí funkce
 * qdisk_drive_has_unsaved_changes() a qdisk_drive_has_ram_changes().
 *
 * Hodnota, která se změnila po klidu, je UI_CHANGE_HOLD_S jantarová. Řádky
 * nesou lidské popisky; název pole struktury je v bublině.
 *
 * License: GPLv3.
 */

#include "ui-imgui/uikit/ui_chip.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"
#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "libs/imgui/imgui.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "i18n.h"

#include "mzarch/mzarch_config.h"

#include "ui-imgui/debugger/chip_window_helpers.h"

#if CFG_HWEXT_HAVE_QDISK
#include "device_request.h"
#include "hw-generic/qdisk/qdisk.h"
#endif

extern "C"
{
    void imgui_qdisk_state_window(bool *p_open);
}

#if CFG_HWEXT_HAVE_QDISK

/** @brief Logická šířka okna QDisk State. */
#define QDISK_WINDOW_W 920.0f
/** @brief Podíl šířky obsahu, který zabírá levý sloupec s registry SIO. */
#define QDISK_LEFT_FRAC 0.58f
/** @brief Počet zapisovacích registrů kanálu SIO (WR0 až WR7). */
#define QDISK_WREG_COUNT 8
/** @brief Počet čtecích registrů kanálu SIO (RR0 až RR2). */
#define QDISK_RREG_COUNT 3

/**
 * @brief Kopie stavu Quick Disku pořízená pod zámkem stavu zařízení.
 *
 * Nese jen to, co okno kreslí. Plní ji qdisk_view_fill(); kreslení už na
 * `g_qdisk` nesahá. Invariant: řetězce jsou vždy ukončené nulou.
 */
struct st_QDISK_VIEW
{
    bool connected;                    /**< řadič je připojený */
    unsigned type;                     /**< QDISK_TYPE_* */
    unsigned status;                   /**< stavové slovo mechaniky (QDSTS_*) */
    unsigned reg_addr[2];              /**< vybraný registr kanálů A a B */
    uint8_t wreg[2][QDISK_WREG_COUNT]; /**< WR0 až WR7 kanálů A a B */
    uint8_t rreg[2][QDISK_RREG_COUNT]; /**< RR0 až RR2 kanálů A a B */
    char filename[1024];               /**< cesta k obrazu */
    unsigned image_position;           /**< poloha hlavy v obrazu */
    int storage_mode;                  /**< en_QDISK_STORAGE_MODE */
    bool readonly;                     /**< výsledná ochrana proti zápisu */
    bool user_readonly;                /**< ochrana nastavená uživatelem */
    bool fs_readonly;                  /**< soubor nejde zapisovat */
    unsigned out_crc16;                /**< out_crc16 */
    bool handler_valid;                /**< ovladač obrazu je otevřený */
    int handler_type;                  /**< en_HANDLER_TYPE (platí při handler_valid) */
    unsigned handler_status;           /**< stav ovladače (platí při handler_valid) */
    size_t mem_size;                   /**< velikost bufferu (jen paměťový ovladač) */
    size_t mem_open_size;              /**< velikost požadovaná při otevření (jen paměťový ovladač) */
    bool mem_updated;                  /**< proběhl zápis do bufferu (jen paměťový ovladač) */
    bool unsaved_changes;              /**< qdisk_drive_has_unsaved_changes() */
    bool ram_changes;                  /**< qdisk_drive_has_ram_changes() */
    unsigned virt_status;              /**< st_QDISK_VRTSTS */
    unsigned virt_files_count;         /**< virt_files_count */
    unsigned virt_file_num;            /**< virt_file_num */
    char virt_saved_filename[sizeof(((st_QDISK *)0)->virt_saved_filename)]; /**< virt_saved_filename */
    unsigned virt_mzfbody_size;        /**< virt_mzfbody_size */
    bool mzf_open;                     /**< soubor MZF je otevřený */
};

/**
 * @brief Paměť zvýraznění změn okna.
 *
 * Nuluje se, když se okno minulý snímek nekreslilo (po otevření začíná bez historie).
 */
static struct
{
    st_UI_CHANGE status;                    /**< stavové slovo mechaniky */
    st_UI_CHANGE wreg[QDISK_WREG_COUNT][2]; /**< WR0 až WR7 */
    st_UI_CHANGE rreg[QDISK_RREG_COUNT][2]; /**< RR0 až RR2 */
    st_UI_CHANGE reg_addr[2];               /**< ukazatele registrů */
    st_UI_CHANGE position;                  /**< poloha hlavy */
    st_UI_CHANGE storage;                   /**< režim ukládání */
    st_UI_CHANGE readonly;                  /**< ochrana proti zápisu */
    st_UI_CHANGE crc;                       /**< out_crc16 */
    st_UI_CHANGE handler_type;              /**< typ ovladače */
    st_UI_CHANGE handler_status;            /**< stav ovladače */
    st_UI_CHANGE mem_size;                  /**< velikost bufferu */
    st_UI_CHANGE mem_open_size;             /**< velikost při otevření */
    st_UI_CHANGE virt_status;               /**< stav virtuálního režimu */
    st_UI_CHANGE virt_files;                /**< počet souborů */
    st_UI_CHANGE virt_file_num;             /**< současný soubor */
    st_UI_CHANGE virt_body_size;            /**< velikost těla MZF */
    st_UI_CHANGE virt_mzf;                  /**< soubor MZF otevřený */
} s_chg;

/** @brief Číslo snímku, ve kterém se okno naposledy kreslilo. */
static int s_last_frame = -100;

/** @brief Jména stavů virtuálního režimu podle výčtu st_QDISK_VRTSTS (bez předpony QDISK_VRTSTS_); nepřekládají se. */
static const char *const k_qdisk_virt_status_names[] = {
    "QDHEADER", "MZFHEAD", "MZFBODY", "FREE_FILEAREA", "WR_MZFHEAD", "WR_MZFBODY", "FORMATING",
};

/** @brief Počet položek pole. */
#define QDISK_COUNTOF(a) ((unsigned)(sizeof(a) / sizeof((a)[0])))

/**
 * @brief Zkopíruje stav Quick Disku do místní struktury.
 *
 * Kopíruje pod zámkem stavu zařízení, aby emulátorové vlákno mezitím
 * neprovedlo zásah (vložení nebo vysunutí obrazu), který mění jméno souboru
 * a ovladač obrazu. Pod zámkem se nevolá ImGui a nic se nealokuje.
 *
 * @param[out] v Cílová struktura; nesmí být NULL.
 * @pre UI vlákno. Drží-li volající zámek stavu zařízení už sám, funkce ho znovu nebere (zámek není rekurzivní).
 * @post Zámek je ve stejném stavu jako před voláním.
 */
static void qdisk_view_fill(st_QDISK_VIEW *v)
{
    const bool take_lock = !device_state_lock_held();
    if (take_lock) device_state_lock();
    v->connected = g_qdisk.connected == QDISK_CONNECTED;
    v->type = g_qdisk.type;
    v->status = g_qdisk.status;
    for (int ch = 0; ch < 2; ch++)
    {
        const st_QDSIO_CHANNEL *c = &g_qdisk.channel[ch];
        v->reg_addr[ch] = (unsigned)c->REG_addr;
        memcpy(v->wreg[ch], c->Wreg, sizeof(v->wreg[ch]));
        memcpy(v->rreg[ch], c->Rreg, sizeof(v->rreg[ch]));
    }
    memcpy(v->filename, g_qdisk.filename, sizeof(v->filename));
    v->filename[sizeof(v->filename) - 1] = '\0';
    v->image_position = g_qdisk.image_position;
    v->storage_mode = (int)g_qdisk.storage_mode;
    v->readonly = g_qdisk.readonly != 0;
    v->user_readonly = g_qdisk.user_readonly != 0;
    v->fs_readonly = g_qdisk.fs_readonly != 0;
    v->out_crc16 = g_qdisk.out_crc16;
    v->handler_valid = g_qdisk.handler_valid != 0;
    v->handler_type = 0;
    v->handler_status = 0;
    v->mem_size = 0;
    v->mem_open_size = 0;
    v->mem_updated = false;
    if (v->handler_valid)
    {
        v->handler_type = (int)g_qdisk.handler.type;
        v->handler_status = (unsigned)g_qdisk.handler.status;
        if (g_qdisk.handler.type == HANDLER_TYPE_MEMORY)
        {
            v->mem_size = g_qdisk.handler.spec.memspec.size;
            v->mem_open_size = g_qdisk.handler.spec.memspec.open_size;
            v->mem_updated = g_qdisk.handler.spec.memspec.updated != 0;
        }
    }
    v->unsaved_changes = qdisk_drive_has_unsaved_changes() != 0;
    v->ram_changes = qdisk_drive_has_ram_changes() != 0;
    v->virt_status = g_qdisk.virt_status;
    v->virt_files_count = g_qdisk.virt_files_count;
    v->virt_file_num = g_qdisk.virt_file_num;
    memcpy(v->virt_saved_filename, g_qdisk.virt_saved_filename, sizeof(v->virt_saved_filename));
    v->virt_saved_filename[sizeof(v->virt_saved_filename) - 1] = '\0';
    v->virt_mzfbody_size = g_qdisk.virt_mzfbody_size;
    v->mzf_open = g_qdisk.mzf_fp != NULL;
    if (take_lock) device_state_unlock();
}

/**
 * @brief Přeložené jméno režimu Quick Disku.
 * @param type Hodnota QDISK_TYPE_*.
 * @return Přeložený text; pro neznámou hodnotu "?".
 */
static const char *qdisk_type_text(unsigned type)
{
    switch (type)
    {
        case QDISK_TYPE_IMAGE:
            return _("Image");
        case QDISK_TYPE_VIRTUAL:
            return _("Virtual");
        case QDISK_TYPE_UNICARD:
            return _("Unicard");
        default:
            return "?";
    }
}

/**
 * @brief Přeložené jméno režimu ukládání obrazu.
 * @param mode Hodnota en_QDISK_STORAGE_MODE.
 * @return Přeložený text; pro neznámou hodnotu "?".
 */
static const char *qdisk_storage_text(int mode)
{
    switch (mode)
    {
        case QDISK_STORAGE_CACHED:
            return _("cached");
        case QDISK_STORAGE_DIRECT:
            return _("direct");
        case QDISK_STORAGE_DISCARD:
            return _("discard");
        default:
            return "?";
    }
}

/**
 * @brief Pás stavového slova mechaniky.
 * @param v Kopie stavu.
 */
static void render_qdisk_status(const st_QDISK_VIEW *v)
{
    /* popisky nad buňkami od bitu 3 k bitu 0: zkrácená jména konstant QDSTS_* */
    static const char *const captions[4] = {"READONLY", "SYNC", "HEAD HOME", "READY"};
    char tag[96];
    snprintf(tag, sizeof(tag), "%s, %s", qdisk_type_text(v->type), v->connected ? _("connected") : _("not connected"));

    ui_reg_band_begin(_("Drive status"), tag);
    ui_reg_band_value_ex(v->status & 0x0Fu, 4, &s_chg.status, captions, 0u);
    ui_reg_band_end();
    chip_tooltip(_("Drive state word of the emulation: bit 0 IMG_READY, bit 1 HEAD_HOME, bit 2 IMG_SYNC, bit 3 IMG_READONLY (write protected)"),
                 "status, type, connected");
}

/**
 * @brief Levý sloupec: registry SIO obou kanálů a ukazatele vybraného registru.
 * @param v Kopie stavu.
 */
static void render_qdisk_sio(const st_QDISK_VIEW *v)
{
    const char *const columns[2] = {_("Channel A"), _("Channel B")};
    char name[8];

    ui_chip_section(_("SIO registers"));
    if (ui_cmp_table_begin("qd_sio", columns, 2))
    {
        for (int i = 0; i < QDISK_WREG_COUNT; i++)
        {
            snprintf(name, sizeof(name), "WR%d", i);
            ui_cmp_row(name);
            for (int ch = 0; ch < 2; ch++) ui_cmp_cell_reg(v->wreg[ch][i], 8, &s_chg.wreg[i][ch]);
        }
        ui_cmp_divider();
        for (int i = 0; i < QDISK_RREG_COUNT; i++)
        {
            snprintf(name, sizeof(name), "RR%d", i);
            ui_cmp_row(name);
            for (int ch = 0; ch < 2; ch++) ui_cmp_cell_reg(v->rreg[ch][i], 8, &s_chg.rreg[i][ch]);
        }
        ui_cmp_table_end();
    }

    char buf[2][8];
    for (int ch = 0; ch < 2; ch++) snprintf(buf[ch], sizeof(buf[ch]), "%u", v->reg_addr[ch]);
    ui_strip_begin();
    ui_strip_text(_("Register pointer A"), buf[0], true, UI_STATUS_REC, &s_chg.reg_addr[0], v->reg_addr[0]);
    chip_tooltip(_("Register selected for the next write to the control port"), "channel[A].REG_addr");
    ui_strip_text(_("Register pointer B"), buf[1], true, UI_STATUS_REC, &s_chg.reg_addr[1], v->reg_addr[1]);
    chip_tooltip(_("Register selected for the next write to the control port"), "channel[B].REG_addr");
    ui_strip_end();
}

/**
 * @brief Řádek tabulky "jméno hodnota" s textem.
 * @param name     Přeložené jméno řádku.
 * @param tip      Přeložený text bubliny; NULL = jen interní název.
 * @param internal Název pole struktury (do bubliny).
 * @param text     Hodnota.
 * @param dimmed   true = vedlejší barvou.
 * @param chg      Paměť změny; NULL = bez zvýraznění.
 * @param value    Hodnota, podle které se pozná změna.
 */
static void kv_text(const char *name, const char *tip, const char *internal, const char *text, bool dimmed, st_UI_CHANGE *chg, uint64_t value)
{
    ui_kv_row(name);
    chip_tooltip(tip, internal);
    ui_kv_text(text, dimmed, chg, value);
}

/**
 * @brief Řádek tabulky "jméno hodnota" s příznakem.
 * @param name     Přeložené jméno řádku.
 * @param tip      Přeložený text bubliny; NULL = jen interní název.
 * @param internal Název pole struktury (do bubliny).
 * @param on       Stav příznaku.
 */
static void kv_flag(const char *name, const char *tip, const char *internal, bool on)
{
    ui_kv_row(name);
    chip_tooltip(tip, internal);
    ui_flag(on);
}

/**
 * @brief Pravý sloupec: mechanika a úložiště, v režimu VIRTUAL navíc stav virtuálního režimu.
 *
 * Řádky ovladače obrazu jsou vidět vždy; bez otevřeného ovladače (a řádky
 * paměťového bufferu u souborového ovladače) mají pomlčku, aby okno neměnilo výšku.
 *
 * @param v Kopie stavu.
 */
static void render_qdisk_drive(const st_QDISK_VIEW *v)
{
    char buf[96];

    ui_chip_section(_("Drive / Storage"));
    if (ui_kv_table_begin("qd_drive"))
    {
        ui_kv_row(_("File"));
        chip_tooltip(NULL, "filename");
        if (v->filename[0]) ui_path_text(v->filename, 0.0f);
        else ui_kv_text("-", true, NULL, 0);

        const float frac = (QDISK_IMAGE_MAX_SIZE > 0) ? (float)v->image_position / (float)QDISK_IMAGE_MAX_SIZE : 0.0f;
        snprintf(buf, sizeof(buf), "%u / %u (%.1f %%)", v->image_position, (unsigned)QDISK_IMAGE_MAX_SIZE, (double)(100.0f * frac));
        kv_text(_("Head position (bytes)"), NULL, "image_position", buf, false, &s_chg.position, v->image_position);
        ui_kv_row("");
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + floorf(ui_px(4.0f)));
        ui_progress_thin(frac);

        kv_text(_("Storage mode"), NULL, "storage_mode", qdisk_storage_text(v->storage_mode), false, &s_chg.storage, (uint64_t)v->storage_mode);

        {
            const char *base = v->readonly ? _("yes") : _("no");
            if (v->user_readonly && v->fs_readonly) snprintf(buf, sizeof(buf), "%s (%s, %s)", base, _("user"), _("file system"));
            else if (v->user_readonly) snprintf(buf, sizeof(buf), "%s (%s)", base, _("user"));
            else if (v->fs_readonly) snprintf(buf, sizeof(buf), "%s (%s)", base, _("file system"));
            else snprintf(buf, sizeof(buf), "%s", base);
            kv_text(_("Read-only"), _("Effective write protection; in brackets the reasons kept separately (user setting, file system)"),
                    "readonly, user_readonly, fs_readonly", buf, false, &s_chg.readonly,
                    (v->readonly ? 1u : 0u) | (v->user_readonly ? 2u : 0u) | (v->fs_readonly ? 4u : 0u));
        }

        ui_kv_row(_("Output CRC16"));
        chip_tooltip(NULL, "out_crc16");
        ui_hex_text(v->out_crc16, 4, ui_change_update(&s_chg.crc, v->out_crc16));

        kv_flag(_("Image open"), _("1 = the image handler is open"), "handler_valid", v->handler_valid);

        const bool mem = v->handler_valid && v->handler_type == HANDLER_TYPE_MEMORY;
        if (v->handler_valid)
        {
            const char *htype = (v->handler_type == HANDLER_TYPE_MEMORY) ? "MEMORY" : (v->handler_type == HANDLER_TYPE_FILE) ? "FILE" : "?";
            kv_text(_("Handler type"), NULL, "handler.type", htype, false, &s_chg.handler_type, (uint64_t)v->handler_type);

            ui_kv_row(_("Handler status"));
            chip_tooltip(NULL, "handler.status (HANDLER_STATUS_READY, HANDLER_STATUS_READ_ONLY)");
            ui_hex_text(v->handler_status, 2, ui_change_update(&s_chg.handler_status, v->handler_status));
            snprintf(buf, sizeof(buf), "READY=%d RO=%d", (v->handler_status & HANDLER_STATUS_READY) ? 1 : 0,
                     (v->handler_status & HANDLER_STATUS_READ_ONLY) ? 1 : 0);
            ImGui::SameLine(0.0f, floorf(ui_px(UI_ROW_GAP)));
            ui_kv_text(buf, false, NULL, 0);
        }
        else
        {
            kv_text(_("Handler type"), NULL, "handler.type", "-", true, &s_chg.handler_type, UINT64_MAX);
            kv_text(_("Handler status"), NULL, "handler.status (HANDLER_STATUS_READY, HANDLER_STATUS_READ_ONLY)", "-", true, NULL, 0);
            ui_change_update(&s_chg.handler_status, UINT64_MAX);
        }

        if (mem)
        {
            snprintf(buf, sizeof(buf), "%zu B", v->mem_size);
            kv_text(_("Buffer size"), NULL, "handler.spec.memspec.size", buf, false, &s_chg.mem_size, (uint64_t)v->mem_size);
            snprintf(buf, sizeof(buf), "%zu B", v->mem_open_size);
            kv_text(_("Size requested at open"), NULL, "handler.spec.memspec.open_size", buf, false, &s_chg.mem_open_size, (uint64_t)v->mem_open_size);
            kv_flag(_("Buffer written"), _("1 = a write into the buffer has happened"), "handler.spec.memspec.updated", v->mem_updated);
        }
        else
        {
            kv_text(_("Buffer size"), NULL, "handler.spec.memspec.size", "-", true, &s_chg.mem_size, UINT64_MAX);
            kv_text(_("Size requested at open"), NULL, "handler.spec.memspec.open_size", "-", true, &s_chg.mem_open_size, UINT64_MAX);
            kv_text(_("Buffer written"), _("1 = a write into the buffer has happened"), "handler.spec.memspec.updated", "-", true, NULL, 0);
        }

        kv_flag(_("Unsaved changes"), NULL, "qdisk_drive_has_unsaved_changes()", v->unsaved_changes);
        kv_flag(_("Changes in RAM"), NULL, "qdisk_drive_has_ram_changes()", v->ram_changes);
        ui_kv_table_end();
    }

    if (v->type != QDISK_TYPE_VIRTUAL) return;

    ui_chip_section(_("Virtual mode"));
    if (ui_kv_table_begin("qd_virtual"))
    {
        if (v->virt_status < QDISK_COUNTOF(k_qdisk_virt_status_names))
            snprintf(buf, sizeof(buf), "%u  %s", v->virt_status, k_qdisk_virt_status_names[v->virt_status]);
        else
            snprintf(buf, sizeof(buf), "%u", v->virt_status);
        kv_text(_("Virtual state"), NULL, "virt_status", buf, false, &s_chg.virt_status, v->virt_status);
        snprintf(buf, sizeof(buf), "%u", v->virt_files_count);
        kv_text(_("Files"), NULL, "virt_files_count", buf, false, &s_chg.virt_files, v->virt_files_count);
        snprintf(buf, sizeof(buf), "%u", v->virt_file_num);
        kv_text(_("Current file"), NULL, "virt_file_num", buf, false, &s_chg.virt_file_num, v->virt_file_num);
        kv_text(_("Saved file name"), NULL, "virt_saved_filename", v->virt_saved_filename[0] ? v->virt_saved_filename : "-",
                !v->virt_saved_filename[0], NULL, 0);
        snprintf(buf, sizeof(buf), "%u", v->virt_mzfbody_size);
        kv_text(_("MZF body size"), NULL, "virt_mzfbody_size", buf, false, &s_chg.virt_body_size, v->virt_mzfbody_size);
        kv_text(_("MZF file"), NULL, "mzf_fp", v->mzf_open ? _("open") : _("closed"), !v->mzf_open, &s_chg.virt_mzf, v->mzf_open ? 1u : 0u);
        ui_kv_table_end();
    }
}

#endif /* CFG_HWEXT_HAVE_QDISK */

/**
 * @brief Okno QDisk State: pás stavu mechaniky, registry SIO a stav úložiště.
 *
 * Okno má pevnou šířku QDISK_WINDOW_W a výšku podle obsahu (v režimu
 * VIRTUAL přibývá oddíl "Virtual mode"). Stav se jednou za snímek zkopíruje
 * pod zámkem stavu zařízení (qdisk_view_fill()); kreslí se z kopie.
 * V buildu bez `CFG_HWEXT_HAVE_QDISK` funkce nic nedělá.
 *
 * @param p_open Příznak otevření okna; křížek a Esc ho nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void imgui_qdisk_state_window(bool *p_open)
{
#if CFG_HWEXT_HAVE_QDISK

    const st_UI_WINDOW_SPEC win_spec = { _("QDisk State"), "QDisk State##QDisk State", QDISK_WINDOW_W, 0.0f, QDISK_WINDOW_W, 0.0f,
                                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize, UI_WINDOW_PLACE_PORTRAIT,
                                         UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open))
    {
        const bool do_close = ui_window_escape_pressed();
        if (ui_change_frame_gap(&s_last_frame)) memset(&s_chg, 0, sizeof(s_chg));

        static st_QDISK_VIEW view;
        qdisk_view_fill(&view);

        render_qdisk_status(&view);

        const float avail = floorf(ImGui::GetContentRegionAvail().x);
        const float gap = floorf(ui_px(UI_GROUP_GAP + UI_ROW_GAP));
        const float left_w = floorf((avail - gap) * QDISK_LEFT_FRAC);
        const float right_w = avail - gap - left_w;
        const ImGuiChildFlags child_flags = ImGuiChildFlags_AutoResizeY;
        const ImGuiWindowFlags win_flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        if (ImGui::BeginChild("qd_left", ImVec2(left_w, 0.0f), child_flags, win_flags)) render_qdisk_sio(&view);
        ImGui::EndChild();
        ImGui::SameLine(0.0f, gap);
        if (ImGui::BeginChild("qd_right", ImVec2(right_w, 0.0f), child_flags, win_flags)) render_qdisk_drive(&view);
        ImGui::EndChild();
        ImGui::PopStyleVar();

        if (do_close) *p_open = false;
    }
    ui_window_end();
#else
    (void)p_open;
#endif
}
