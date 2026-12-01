/**
 * @file   pcg_view_project.cpp
 * @brief  Dokument okna PCG Editor: seznam spritů, aktivní sprite, příznak neuložené změny, soubor
 *         projektu a režim Live / Project.
 *
 * Sprity žijí v těle okna (ne ve stroji ani v INI); bez uložení projektu se při ukončení
 * emulátoru ztratí. Jména spritů jsou v dokumentu jedinečná: přidání a kopie při kolizi
 * doplní příponu `_2`, `_3`, ... (u kopie za `_copy`). Každá změna seznamu nebo spritu
 * nastaví příznak neuložené změny (`dirty`).
 *
 * Projekt (mz1500_pcg_project.c) nese roviny, paletu, port 0F0h, VRAM, rozvržení archu a sprity.
 * Save project... uloží data, která okno právě ukazuje; Open project... načte sprity
 * a rozvržení a přepne okno do režimu Project: tělo pak kreslí ze snímku projektu
 * (pv_effective_snap()), dokud uživatel nedá Back to Live. Rozvržení archu Live si okno při
 * přechodu do režimu Project zapamatuje: do INI se v režimu Project ukládá ono (ne rozvržení
 * projektu) a Back to Live ho vrátí na arch.
 *
 * Editace v režimu Project mění roviny snímku projektu (pv_project_set_chars(), příznak
 * neuložených změn znaků); do stroje je zapíše až Write to machine... (pcg_view_edit.cpp).
 * Back to Live a Open project se při neuložených změnách znaků zeptají.
 *
 * Celý obsah souboru je pod `#if (MZARCH == 1500) || defined(MZTEST_HEADLESS)` jako tělo
 * okna (pcg_view_ui.cpp).
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include "mzarch/mzarch_config.h"

#if (MZARCH == 1500) || defined(MZTEST_HEADLESS)

#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

#include <glib.h>
#include <glib/gstdio.h>

#ifndef MZTEST_HEADLESS
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#endif

#include "libs/imgui/imgui.h"

#include "i18n.h"
#include "ui-imgui/debugger/pcg/pcg_view_internal.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_window.h"

/**
 * @brief Dokument okna (jediná instance).
 *
 * Invarianty: `sprites.size()` nejvýš @ref PCG_SPRITES_MAX, každý sprite je platný
 * (st_PCG_SPRITE) a jména jsou jedinečná; `active` je -1 právě při prázdném seznamu, jinak
 * index 0 až size - 1.
 */
typedef struct st_PV_PROJECT {
    std::vector<st_PCG_SPRITE> sprites; /**< sprity v pořadí seznamu */
    int active;                         /**< aktivní sprite, -1 = žádný */
    bool dirty;                         /**< změna od posledního uložení nebo načtení projektu */
} st_PV_PROJECT;

/** @brief Dokument okna. */
static st_PV_PROJECT s_doc = {std::vector<st_PCG_SPRITE>(), -1, false};

/** @brief Co udělat po potvrzení nahrazení spritů. */
enum en_PV_PRJ_CONFIRM {
    PV_PRJ_THEN_NONE = 0,  /**< nic */
    PV_PRJ_THEN_DIALOG,    /**< otevřít souborový dialog Open project */
    PV_PRJ_THEN_APPLY      /**< načíst odložený text (`s_prj_pending`) */
};

/**
 * @brief Stav souboru projektu a režimu okna (jediná instance).
 *
 * Invarianty: `snap` platí jen v režimu Project; `live_lay_saved` je true nejvýš v režimu
 * Project (nastaví ho první Open project... z režimu Live, zruší Back to Live); `name` je jméno souboru posledního
 * otevřeného (nebo uloženého v režimu Project) projektu bez cesty; při `confirm_then ==
 * PV_PRJ_THEN_APPLY` drží `s_prj_pending` text čekající na potvrzení.
 */
typedef struct st_PV_PROJECT_FILE {
    int mode;                  /**< PCG_VIEW_MODE_LIVE nebo PCG_VIEW_MODE_PROJECT */
    st_PCG_SNAPSHOT snap;      /**< snímek projektu (roviny, paleta, 0F0h, VRAM; barvy a CG-ROM ze stroje) */
    bool has_screen;           /**< projekt nese VRAM */
    char name[256];            /**< jméno souboru projektu bez cesty */
    char path[PV_PATH_MAX];    /**< plná cesta (UTF-8) posledního projektu, který se úspěšně otevřel ze souboru nebo uložil; prázdná jinak (i v režimu Live, okno ji neukazuje) */
    bool confirm_open;         /**< potvrzení nahrazení spritů je otevřené */
    int confirm_then;          /**< en_PV_PRJ_CONFIRM: co po potvrzení */
    bool open_dialog_req;      /**< otevřít souborový dialog Open project při příštím kreslení */
    bool save_dialog_req;      /**< otevřít souborový dialog Save project při příštím kreslení */
    bool error_open;           /**< modál chyby projektu je otevřený */
    char error_text[768];      /**< text modálu chyby */
    bool live_lay_saved;       /**< `live_lay` platí (zapamatované při přechodu z Live do Project) */
    st_PCG_VIEW_LAYOUT live_lay; /**< rozvržení archu Live; do INI se v režimu Project ukládá toto */
    bool planes_dirty;         /**< editace změnila roviny projektu od načtení nebo uložení (jen v režimu Project) */
    bool discard_open;         /**< potvrzení Back to Live se zahozením změn znaků je otevřené */
} st_PV_PROJECT_FILE;

/** @brief Stav souboru projektu a režimu okna. */
static st_PV_PROJECT_FILE s_prj;
/** @brief Text projektu čekající na potvrzení nahrazení spritů. */
static std::string s_prj_pending;
/** @brief Jméno souboru odloženého textu. */
static std::string s_prj_pending_name;

/** @brief Klíč souborového dialogu Open project (v aplikaci jedinečný). */
#define PCG_PROJECT_OPEN_FD_KEY "PcgProjectOpenFch"
/** @brief Klíč souborového dialogu Save project (v aplikaci jedinečný). */
#define PCG_PROJECT_SAVE_FD_KEY "PcgProjectSaveFch"
/** @brief Přípona souboru projektu (obsah JSON). */
#define PCG_PROJECT_EXT ".mzpcg"

void pv_project_reset(void)
{
    s_doc.sprites.clear();
    s_doc.active = -1;
    s_doc.dirty = false;
    memset(&s_prj, 0, sizeof(s_prj));
    s_prj.mode = PCG_VIEW_MODE_LIVE;
    s_prj_pending.clear();
    s_prj_pending_name.clear();
}

unsigned pv_doc_count(void)
{
    return (unsigned)s_doc.sprites.size();
}

st_PCG_SPRITE *pv_doc_get(int i)
{
    if (i < 0 || (size_t)i >= s_doc.sprites.size()) return NULL;
    return &s_doc.sprites[(size_t)i];
}

int pv_doc_active(void)
{
    return s_doc.active;
}

void pv_doc_set_active(int i)
{
    if (i >= 0 && (size_t)i < s_doc.sprites.size()) s_doc.active = i;
}

bool pv_doc_dirty(void)
{
    return s_doc.dirty;
}

void pv_doc_touch(void)
{
    s_doc.dirty = true;
}

/**
 * @brief Je jméno v dokumentu už použité?
 * @param name Jméno.
 * @param skip Index spritu, který se nepočítá (přejmenování sebe sama), -1 = žádný.
 */
static bool pv_doc_name_used(const char *name, int skip)
{
    for (size_t i = 0; i < s_doc.sprites.size(); i++) {
        if ((int)i == skip) continue;
        if (strcmp(s_doc.sprites[i].name, name) == 0) return true;
    }
    return false;
}

/**
 * @brief Složí jméno ze základu a přípony; základ se zkrátí (na hranici znaku UTF-8), aby jméno mělo nejvýš 31 bajtů.
 * @param base   Základ.
 * @param suffix Přípona (ASCII).
 * @param[out] out Výstup @ref PCG_SPRITE_NAME_MAX bajtů.
 */
static void pv_doc_compose_name(const char *base, const char *suffix, char out[PCG_SPRITE_NAME_MAX])
{
    const size_t sl = strlen(suffix);
    size_t bl = strlen(base);
    const size_t room = (PCG_SPRITE_NAME_MAX - 1u > sl) ? PCG_SPRITE_NAME_MAX - 1u - sl : 0u;
    if (bl > room) {
        bl = room;
        /* nezkracovat uprostřed znaku UTF-8: ustoupit z pokračovacích bajtů */
        while (bl > 0 && (((unsigned char)base[bl]) & 0xC0u) == 0x80u) bl--;
    }
    memcpy(out, base, bl);
    memcpy(out + bl, suffix, sl);
    out[bl + sl] = 0;
}

/**
 * @brief Jedinečné jméno ze základu: základ sám, nebo základ s příponou `_2`, `_3`, ...
 * @param base Základ (platné jméno).
 * @param[out] out Výstup @ref PCG_SPRITE_NAME_MAX bajtů.
 */
static void pv_doc_unique_from(const char *base, char out[PCG_SPRITE_NAME_MAX])
{
    if (!pv_doc_name_used(base, -1)) {
        snprintf(out, PCG_SPRITE_NAME_MAX, "%s", base);
        return;
    }
    for (unsigned k = 2; k < 100000u; k++) {
        char suffix[16];
        snprintf(suffix, sizeof(suffix), "_%u", k);
        pv_doc_compose_name(base, suffix, out);
        if (!pv_doc_name_used(out, -1)) return;
    }
}

void pv_doc_unique_name(const char *prefix, char *out, size_t size)
{
    char name[PCG_SPRITE_NAME_MAX];
    name[0] = 0;
    for (unsigned k = 1; k < 100000u; k++) {
        char suffix[16];
        snprintf(suffix, sizeof(suffix), "_%u", k);
        pv_doc_compose_name(prefix, suffix, name);
        if (!pv_doc_name_used(name, -1)) break;
    }
    if (size > 0) snprintf(out, size, "%s", name);
}

int pv_doc_add(const st_PCG_SPRITE *s)
{
    if (s_doc.sprites.size() >= PCG_SPRITES_MAX) return -1;
    st_PCG_SPRITE n = *s;
    pv_doc_unique_from(s->name, n.name);
    s_doc.sprites.push_back(n);
    s_doc.dirty = true;
    return (int)s_doc.sprites.size() - 1;
}

bool pv_doc_remove(int i)
{
    if (i < 0 || (size_t)i >= s_doc.sprites.size()) return false;
    s_doc.sprites.erase(s_doc.sprites.begin() + i);
    const int n = (int)s_doc.sprites.size();
    if (n == 0) s_doc.active = -1;
    else if (s_doc.active > i || s_doc.active >= n) s_doc.active--;
    s_doc.dirty = true;
    return true;
}

int pv_doc_duplicate(int i)
{
    const st_PCG_SPRITE *src = pv_doc_get(i);
    if (!src || s_doc.sprites.size() >= PCG_SPRITES_MAX) return -1;
    st_PCG_SPRITE n = *src;
    char base[PCG_SPRITE_NAME_MAX];
    pv_doc_compose_name(src->name, "_copy", base);
    pv_doc_unique_from(base, n.name);
    s_doc.sprites.insert(s_doc.sprites.begin() + i + 1, n);
    if (s_doc.active > i) s_doc.active++;
    s_doc.dirty = true;
    return i + 1;
}

bool pv_doc_move(int i, int delta)
{
    const int j = i + delta;
    const int n = (int)s_doc.sprites.size();
    if (i < 0 || i >= n || j < 0 || j >= n || delta == 0) return false;
    const st_PCG_SPRITE t = s_doc.sprites[(size_t)i];
    s_doc.sprites.erase(s_doc.sprites.begin() + i);
    s_doc.sprites.insert(s_doc.sprites.begin() + j, t);
    /* aktivní sprite jde se svým řádkem */
    if (s_doc.active == i) s_doc.active = j;
    else if (delta > 0 && s_doc.active > i && s_doc.active <= j) s_doc.active--;
    else if (delta < 0 && s_doc.active >= j && s_doc.active < i) s_doc.active++;
    s_doc.dirty = true;
    return true;
}

bool pv_doc_rename(int i, const char *name)
{
    st_PCG_SPRITE *s = pv_doc_get(i);
    if (!s || !mz1500_pcg_sprite_name_valid(name) || pv_doc_name_used(name, i)) return false;
    if (strcmp(s->name, name) == 0) return true;
    memset(s->name, 0, sizeof(s->name));
    memcpy(s->name, name, strlen(name));
    s_doc.dirty = true;
    return true;
}

/* ================================================================
 * Režim Live / Project
 * ================================================================ */

bool pv_project_mode(void)
{
    return s_prj.mode == PCG_VIEW_MODE_PROJECT;
}

bool pv_project_has_screen(void)
{
    return pv_project_mode() && s_prj.has_screen;
}

const st_PCG_SNAPSHOT *pv_effective_snap(const st_PCG_SNAPSHOT *live)
{
    if (!pv_project_mode()) return live;
    /* tabulka barev a CG-ROM jsou vlastnost displeje a ROM, ne dat projektu */
    if (live->valid) {
        memcpy(s_prj.snap.color_rgb, live->color_rgb, sizeof(s_prj.snap.color_rgb));
        memcpy(s_prj.snap.cgrom, live->cgrom, sizeof(s_prj.snap.cgrom));
    }
    s_prj.snap.valid = true;
    return &s_prj.snap;
}

void pv_project_back_to_live(void)
{
    if (!pv_project_mode()) return;
    s_prj.mode = PCG_VIEW_MODE_LIVE;
    if (s_prj.live_lay_saved) {
        pv_layout_apply(&s_prj.live_lay);
        s_prj.live_lay_saved = false;
    }
    /* neuložené změny znaků projektu se zahodí s projektem, jejich kroky undo také */
    s_prj.planes_dirty = false;
    pv_edit_project_undo_clear();
    pv_history_reset();
}

void pv_project_back_to_live_request(void)
{
    if (!pv_project_mode()) return;
    if (s_prj.planes_dirty) {
        s_prj.discard_open = true;
        return;
    }
    pv_project_back_to_live();
}

void pv_project_set_chars(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_SET *chars)
{
    if (!pv_project_mode() || mz1500_pcg_edit_set_count(chars) == 0) return;
    uint8_t b[PCG_EDIT_CHAR_BYTES];
    for (unsigned c = 0; c < MZ1500_PCG_CHARS; c++) {
        if (!mz1500_pcg_edit_set_has(chars, c)) continue;
        mz1500_pcg_edit_char_get(plane, c, b);
        mz1500_pcg_edit_char_set(s_prj.snap.plane, c, b, NULL);
    }
    s_prj.planes_dirty = true;
    pv_doc_touch();
}

bool pv_project_planes_dirty(void)
{
    return pv_project_mode() && s_prj.planes_dirty;
}

bool pv_project_live_layout(st_PCG_VIEW_LAYOUT *out)
{
    if (!pv_project_mode() || !s_prj.live_lay_saved) return false;
    *out = s_prj.live_lay;
    return true;
}

/* ================================================================
 * Soubor projektu
 * ================================================================ */

/**
 * @brief Připraví text modálu chyby projektu (příčina, soubor, podrobnost) a modál otevře.
 * @param cause  Přeložená příčina.
 * @param file   Soubor (cesta nebo jméno).
 * @param detail Podrobnost (zpráva GLib); NULL = žádná.
 */
static void pv_prj_error(const char *cause, const char *file, const char *detail)
{
    char file_line[400];
    snprintf(file_line, sizeof(file_line), _("File: %s"), file);
    if (detail && detail[0]) snprintf(s_prj.error_text, sizeof(s_prj.error_text), "%s\n\n%s\n%s", cause, file_line, detail);
    else snprintf(s_prj.error_text, sizeof(s_prj.error_text), "%s\n\n%s", cause, file_line);
    s_prj.error_open = true;
}

/**
 * @brief Přeložený důvod chyby čtení projektu.
 * @param e Výsledek mz1500_pcg_project_from_json() (ne PCG_PROJECT_OK).
 * @return Přeložený text.
 */
static const char *pv_prj_err_text(en_PCG_PROJECT_ERR e)
{
    switch (e) {
        case PCG_PROJECT_ERR_JSON:
            return _("The file is not a valid JSON document.");
        case PCG_PROJECT_ERR_FORMAT:
            return _("The file is not a PCG project.");
        case PCG_PROJECT_ERR_VERSION:
            return _("The project was saved by a newer version of the emulator.");
        case PCG_PROJECT_ERR_PCG:
            return _("The PCG data in the project is damaged.");
        case PCG_PROJECT_ERR_PALETTE:
            return _("The palette or the port 0xF0 value in the project is invalid.");
        case PCG_PROJECT_ERR_SCREEN:
            return _("The screen data in the project is damaged.");
        case PCG_PROJECT_ERR_SPRITES:
            return _("The sprites in the project are invalid.");
        default:
            return _("The project could not be opened.");
    }
}

en_PCG_PROJECT_ERR pv_prj_apply(const char *text, size_t len, const char *name, bool report, bool *sheet_ignored_out)
{
    if (sheet_ignored_out) *sheet_ignored_out = false;
    st_PCG_PROJECT *p = g_new0(st_PCG_PROJECT, 1); /* asi 520 KB: jen na haldě */
    bool sheet_ignored = false;
    const en_PCG_PROJECT_ERR e = mz1500_pcg_project_from_json(text, len, p, &sheet_ignored);
    if (e != PCG_PROJECT_OK) {
        if (report) pv_prj_error(pv_prj_err_text(e), name, NULL);
        g_free(p);
        return e;
    }
    if (sheet_ignored_out) *sheet_ignored_out = sheet_ignored;

    /* snímek projektu: roviny, paleta, 0F0h, VRAM (bez obrazovky nulová) */
    st_PCG_SNAPSHOT *ps = &s_prj.snap;
    memcpy(ps->plane, p->plane, sizeof(ps->plane));
    memcpy(ps->palette, p->palette, sizeof(ps->palette));
    ps->dmd = p->port_f0;
    s_prj.has_screen = p->has_screen;
    const uint8_t *v = p->vram; /* VRAM po 400h: text, kód PCG, atribut, PCGHI */
    if (!p->has_screen) {
        memset(ps->vram_text, 0, sizeof(ps->vram_text));
        memset(ps->vram_code, 0, sizeof(ps->vram_code));
        memset(ps->vram_attr, 0, sizeof(ps->vram_attr));
        memset(ps->vram_hi, 0, sizeof(ps->vram_hi));
    } else {
        memcpy(ps->vram_text, v + 0x000, sizeof(ps->vram_text));
        memcpy(ps->vram_code, v + 0x400, sizeof(ps->vram_code));
        memcpy(ps->vram_attr, v + 0x800, sizeof(ps->vram_attr));
        memcpy(ps->vram_hi, v + 0xC00, sizeof(ps->vram_hi));
    }
    ps->valid = true;

    /* sprity z projektu, aktivní první */
    s_doc.sprites.clear();
    s_doc.active = -1;
    for (unsigned i = 0; i < p->nsprites; i++) (void)pv_doc_add(&p->sprites[i]);
    if (!s_doc.sprites.empty()) s_doc.active = 0;
    pv_sprites_reset();

    /* rozvržení archu; rozvržení Live si okno pamatuje jen při přechodu z Live (druhý projekt
     * za sebou ho nepřepíše), Back to Live ho vrátí a INI ho v režimu Project ukládá */
    if (!pv_project_mode()) {
        pv_layout_current(&s_prj.live_lay);
        s_prj.live_lay_saved = true;
    }
    if (p->has_sheet) {
        pcg_view_ui_opts()->layout_width = (int)p->sheet_width;
        (void)pcg_view_ui_layout_load_text(p->sheet_sections);
    }
    g_free(p);

    snprintf(s_prj.name, sizeof(s_prj.name), "%s", name);
    s_prj.path[0] = 0; /* cestu doplní volající, který projekt četl ze souboru */
    s_prj.mode = PCG_VIEW_MODE_PROJECT;
    s_prj.planes_dirty = false;
    pv_edit_project_undo_clear(); /* kroky undo patřily předchozímu projektu */
    s_doc.dirty = false;
    pv_ui()->frozen = false;
    pv_history_reset();
    if (sheet_ignored) pv_status_message(_("The sheet layout in the project is invalid and was ignored."), UI_STATUS_WARN);
    return PCG_PROJECT_OK;
}

bool pv_project_needs_confirm(void)
{
    return (s_doc.dirty && !s_doc.sprites.empty()) || pv_project_planes_dirty();
}

/** @brief Krátké jméno pv_project_needs_confirm() pro vnitřní použití v tomto souboru. */
#define pv_prj_needs_confirm() pv_project_needs_confirm()

const char *pv_project_path(void)
{
    return s_prj.path;
}

int pv_project_dialog(void)
{
    if (s_prj.confirm_open) return MCP_PCG_WIN_DIALOG_PROJECT_REPLACE;
    if (s_prj.discard_open) return MCP_PCG_WIN_DIALOG_PROJECT_DISCARD;
    if (s_prj.error_open) return MCP_PCG_WIN_DIALOG_PROJECT_ERROR;
    if (s_prj.open_dialog_req || s_prj.save_dialog_req) return MCP_PCG_WIN_DIALOG_FILE_DIALOG;
    return MCP_PCG_WIN_DIALOG_NONE;
}

/**
 * @brief Stav po úspěšném uložení projektu: dokument ani znaky nemají neuloženou změnu.
 * @param base Jméno souboru bez cesty; v režimu Project se stane jménem projektu v pruhu. NULL = jméno se nemění.
 */
static void pv_prj_mark_saved(const char *base)
{
    s_doc.dirty = false;
    s_prj.planes_dirty = false;
    if (base && pv_project_mode()) snprintf(s_prj.name, sizeof(s_prj.name), "%s", base);
}

int pv_project_open_text(const char *text, size_t len, const char *name)
{
    if (pv_prj_needs_confirm()) {
        s_prj_pending.assign(text, len);
        s_prj_pending_name = name ? name : "";
        s_prj.confirm_then = PV_PRJ_THEN_APPLY;
        s_prj.confirm_open = true;
        return -1;
    }
    return (int)pv_prj_apply(text, len, name ? name : "", true, NULL);
}

char *pv_project_save_text(const st_PCG_SNAPSHOT *snap)
{
    if (!snap->valid) return NULL;
    st_PCG_PROJECT *p = g_new0(st_PCG_PROJECT, 1);
    memcpy(p->plane, snap->plane, sizeof(p->plane));
    for (int i = 0; i < 8; i++) p->palette[i] = (uint8_t)(snap->palette[i] & 0x07);
    p->port_f0 = snap->dmd;
    p->has_screen = true;
    memcpy(p->vram + 0x000, snap->vram_text, 0x400);
    memcpy(p->vram + 0x400, snap->vram_code, 0x400);
    memcpy(p->vram + 0x800, snap->vram_attr, 0x400);
    memcpy(p->vram + 0xC00, snap->vram_hi, 0x400);
    st_PCG_VIEW_LAYOUT lay;
    pv_layout_current(&lay); /* rozvržení, které okno ukazuje (v režimu Project projektu, ne Live z INI) */
    p->sheet_width = lay.width;
    p->has_sheet = mz1500_pcg_view_layout_to_text(&lay, p->sheet_sections, sizeof(p->sheet_sections));
    p->nsprites = (unsigned)s_doc.sprites.size();
    for (unsigned i = 0; i < p->nsprites; i++) p->sprites[i] = s_doc.sprites[i];
    char *json = mz1500_pcg_project_to_json(p);
    g_free(p);
    return json;
}

void pv_project_open_request(void)
{
    if (pv_prj_needs_confirm()) {
        s_prj.confirm_then = PV_PRJ_THEN_DIALOG;
        s_prj.confirm_open = true;
    } else {
        s_prj.open_dialog_req = true;
    }
}

void pv_project_save_request(void)
{
    s_prj.save_dialog_req = true;
}

/** @brief Vynuluje popis chyby souboru (smí být NULL). */
static void pv_io_err_clear(st_PV_IO_ERR *err)
{
    if (err) memset(err, 0, sizeof(*err));
}

int pv_project_open_path(const char *path, bool report, st_PV_IO_ERR *err, bool *sheet_ignored)
{
    pv_io_err_clear(err);
    if (sheet_ignored) *sheet_ignored = false;
    gchar *base = g_path_get_basename(path);
    GStatBuf st;
    if (g_stat(path, &st) == 0 && (guint64)st.st_size > PCG_PROJECT_FILE_MAX) {
        if (report) pv_prj_error(_("The file is too large for a PCG project."), path, NULL);
        if (err) err->kind = PV_IO_TOO_LARGE;
        g_free(base);
        return -1;
    }
    gchar *contents = NULL;
    gsize len = 0;
    GError *gerr = NULL;
    if (!g_file_get_contents(path, &contents, &len, &gerr)) {
        if (report) pv_prj_error(_("Cannot read the file."), path, gerr ? gerr->message : NULL);
        if (err) {
            err->kind = PV_IO_READ;
            snprintf(err->msg, sizeof(err->msg), "%s", gerr ? gerr->message : "");
        }
        if (gerr) g_error_free(gerr);
        g_free(base);
        return -1;
    }
    int rc = 0;
    if (len > PCG_PROJECT_FILE_MAX) {
        if (report) pv_prj_error(_("The file is too large for a PCG project."), path, NULL);
        if (err) err->kind = PV_IO_TOO_LARGE;
        rc = -1;
    } else {
        const en_PCG_PROJECT_ERR e = pv_prj_apply(contents, len, base, report, sheet_ignored);
        if (e != PCG_PROJECT_OK) {
            if (err) {
                err->kind = PV_IO_CONTENT;
                err->code = (int)e;
            }
            rc = -1;
        } else {
            snprintf(s_prj.path, sizeof(s_prj.path), "%s", path);
        }
    }
    g_free(contents);
    g_free(base);
    return rc;
}

int pv_project_save_path(const st_PCG_SNAPSHOT *snap, const char *path, bool report, st_PV_IO_ERR *err, size_t *bytes)
{
    pv_io_err_clear(err);
    if (bytes) *bytes = 0;
    char *json = pv_project_save_text(snap);
    if (!json) {
        if (report) pv_prj_error(_("The project could not be created."), path, NULL);
        if (err) err->kind = PV_IO_ENCODE;
        return -1;
    }
    GError *gerr = NULL;
    if (!g_file_set_contents(path, json, -1, &gerr)) {
        if (report) pv_prj_error(_("Cannot write the file."), path, gerr ? gerr->message : NULL);
        if (err) {
            err->kind = PV_IO_WRITE;
            err->step = PV_IO_STEP_WRITE;
            snprintf(err->msg, sizeof(err->msg), "%s", gerr ? gerr->message : "");
        }
        if (gerr) g_error_free(gerr);
        g_free(json);
        return -1;
    }
    if (bytes) *bytes = strlen(json);
    g_free(json);
    snprintf(s_prj.path, sizeof(s_prj.path), "%s", path);
    gchar *base = g_path_get_basename(path);
    pv_prj_mark_saved(base);
    char msg[160];
    snprintf(msg, sizeof(msg), _("Saved to %s"), base);
    g_free(base);
    pv_status_message(msg, UI_STATUS_OK);
    return 0;
}

/**
 * @brief Otevře souborový dialog projektu (v testech nic).
 * @param save true = Save project, false = Open project.
 */
static void pv_prj_file_dialog(bool save)
{
#ifndef MZTEST_HEADLESS
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton;
    if (save) {
        config.fileName = s_prj.name[0] ? s_prj.name : "pcg_project" PCG_PROJECT_EXT; /* jméno souboru se nepřekládá */
        config.flags |= ImGuiFileDialogFlags_ConfirmOverwrite;
    }
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_MEMORY, config);
    ImGuiFileDialog::Instance()->OpenDialog(save ? PCG_PROJECT_SAVE_FD_KEY : PCG_PROJECT_OPEN_FD_KEY,
                                            save ? _("Save PCG project") : _("Open PCG project"), PCG_PROJECT_EXT, config);
#else
    (void)save;
#endif
}

void pv_project_dialogs(const st_PCG_SNAPSHOT *snap)
{
    /* text podle toho, co se ztratí: změny znaků projektu, nebo jen sprity */
    const char *replace_text = s_prj.planes_dirty ? _("Replace the current project? Unsaved changes will be lost.")
                                                  : _("Replace the current sprites? Unsaved changes will be lost.");
    const int r = ui_confirm_modal("pcg_proj_replace", &s_prj.confirm_open, _("Open Project"), replace_text,
                                   _L("Replace##pcg_proj_replace_ok"), true);
    if (r == 1) {
        if (s_prj.confirm_then == PV_PRJ_THEN_DIALOG) {
            s_prj.open_dialog_req = true;
        } else if (s_prj.confirm_then == PV_PRJ_THEN_APPLY) {
            const std::string text = s_prj_pending;
            const std::string name = s_prj_pending_name;
            (void)pv_prj_apply(text.data(), text.size(), name.c_str(), true, NULL);
        }
    }
    if (r >= 0) {
        s_prj.confirm_then = PV_PRJ_THEN_NONE;
        s_prj_pending.clear();
        s_prj_pending_name.clear();
    }
    /* Back to Live s neuloženými změnami znaků projektu */
    if (ui_confirm_modal("pcg_proj_discard", &s_prj.discard_open, _("Back to Live"), _("Discard the changes to the project characters?"),
                         _L("Discard##pcg_proj_discard_ok"), true) == 1) {
        pv_project_back_to_live();
    }
    if (s_prj.open_dialog_req) {
        s_prj.open_dialog_req = false;
        pv_prj_file_dialog(false);
    }
    if (s_prj.save_dialog_req) {
        s_prj.save_dialog_req = false;
        if (snap->valid) pv_prj_file_dialog(true);
    }
#ifndef MZTEST_HEADLESS
    if (ui_file_dialog_display(PCG_PROJECT_OPEN_FD_KEY)) {
        if (ImGuiFileDialog::Instance()->IsOk()) {
            const std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
            (void)pv_project_open_path(path.c_str(), true, NULL, NULL);
        }
        ImGuiFileDialog::Instance()->Close();
    }
    if (ui_file_dialog_display(PCG_PROJECT_SAVE_FD_KEY)) {
        if (ImGuiFileDialog::Instance()->IsOk() && snap->valid) {
            const std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
            (void)pv_project_save_path(snap, path.c_str(), true, NULL, NULL);
        }
        ImGuiFileDialog::Instance()->Close();
    }
#endif
    (void)ui_message_modal("pcg_proj_error", &s_prj.error_open, _("Project Error"), s_prj.error_text);
#ifdef MZTEST_HEADLESS
    pv_test()->mode = s_prj.mode;
    pv_test()->proj_confirm_open = s_prj.confirm_open;
    pv_test()->proj_error_open = s_prj.error_open;
    pv_test()->proj_discard_open = s_prj.discard_open;
    pv_test()->planes_dirty = pv_project_planes_dirty();
#endif
}

const char *pv_project_name(void)
{
    return pv_project_mode() ? s_prj.name : "";
}

#ifdef MZTEST_HEADLESS
extern "C" int pcg_view_ui_test_project_load(const char *json)
{
    return pv_project_open_text(json, strlen(json), "test.mzpcg");
}

extern "C" char *pcg_view_ui_test_project_save(const st_PCG_SNAPSHOT *live)
{
    char *json = pv_project_save_text(pv_effective_snap(live));
    /* jako úspěšné Save project...: dokument ani znaky nemají neuloženou změnu (jméno projektu se nemění) */
    if (json) pv_prj_mark_saved(NULL);
    return json;
}
#endif

#endif /* (MZARCH == 1500) || defined(MZTEST_HEADLESS) */
