/**
 * @file snap_mzarch.c
 * @brief Snapshot handler: hlavní stav mzarch_main (řídicí struktura emulátoru)
 *
 * Volba HWCOMPAT allow_psg1 (druhý PSG) je stav stroje: snapshot ji obnoví
 * pro běh, INI ([HWCOMPAT] allow_psg1) si drží volbu uživatele
 * (snapshot_config_pin_ini_value). Druhý PSG se zakládá jen při startu
 * emulátoru (mz800_main.c), obnovená volba ho tedy nezaloží [neověřeno,
 * zda to vadí].
 *
 * Číslo kroku a počet přijetí přerušení (step_count, int_ack_count) se
 * ukládají jen mimo hashovací režim: hash periph záznamů vstupů a otisk
 * stroje je nenesou.
 */

#include <stdio.h>
#include <glib.h>

#include "snapshot/snapshot_mgr.h"
#include "snapshot/snapshot_xml.h"
#include "snapshot/snapshot_config.h"
#include "mzarch/mzarch.h"

static en_SNAPSHOT_RESULT snap_mzarch_save(st_SNAPSHOT_CONTEXT *ctx)
{
    snapshot_xml_writer_t *w = snapshot_xml_writer_new();
    snapshot_xml_write_header(w);

    snapshot_xml_open_element(w, "mzarch_state");

    /* Hlavní stav emulátoru */
    /* Dřívější čítač snímků časovače kurzoru. Chování neřídí, ale zůstává
     * v otisku stavu, aby souhlasily otisky v záznamech vstupů starších verzí. */
    snapshot_xml_write_uint(w, "cursor_timer", g_mzarch_main.cursor_timer);
    /* Oscilátor blikání kurzoru (cursor556.h). Mimo otisk stavu ze stejného
     * důvodu; rozejití se pozná až na tom, co program z PC6 odvodí. */
    if (!ctx->for_hash) {
        snapshot_xml_write_uint(w, "cursor556_out", g_mzarch_main.cursor556.out);
        snapshot_xml_write_uint(w, "cursor556_reset", g_mzarch_main.cursor556.reset);
        snapshot_xml_write_uint64(w, "cursor556_flip_total_ticks", g_mzarch_main.cursor556.flip_ticks);
        snapshot_xml_write_uint64(w, "cursor556_release_total_ticks", g_mzarch_main.cursor556.release_ticks);
    }
    snapshot_xml_write_hex16(w, "instruction_addr", g_mzarch_main.instruction_addr);
    snapshot_xml_write_int(w, "instruction_tstates", g_mzarch_main.instruction_tstates);
    snapshot_xml_write_int(w, "instruction_insideop_sync_ticks",
                           g_mzarch_main.instruction_insideop_sync_ticks);

    /* Datová sběrnice a PIO */
    snapshot_xml_write_hex8(w, "regDBUS_latch", g_mzarch_main.regDBUS_latch);
    snapshot_xml_write_int(w, "pio8255_ct53g7", g_mzarch_main.pio8255_ct53g7);

    /* Event - plánovaná událost hlavní smyčky. Při čekající pauze
     * (MZEVENT_BREAK_EMULATION_PAUSED) nebo synchronizaci rychlosti je jiná
     * při stejném stavu stroje, hash ji proto vynechá. */
    if (!ctx->for_hash) {
        snapshot_xml_open_element(w, "event");
        snapshot_xml_write_int(w, "event_name", (int)g_mzarch_main.event.event_name);
        snapshot_xml_write_uint(w, "ticks", g_mzarch_main.event.ticks);
        snapshot_xml_close_element(w); /* event */
        /* Číslo kroku a počet přijetí přerušení: adresa hranice pro
         * krokování zpět. Mimo hash, aby se hashe záznamů vstupů a otisk
         * stroje nezměnily (nejsou chováním stroje). */
        snapshot_xml_write_uint64(w, "step_count", g_mzarch_main.step_count);
        snapshot_xml_write_uint(w, "int_ack_count", g_mzarch_main.int_ack_count);
    }

    /* Přerušení */
    snapshot_xml_write_uint(w, "interrupt", g_mzarch_main.interrupt);
    snapshot_xml_write_uint64(w, "interrupt_rise_total_ticks", g_mzarch_main.interrupt_rise_total_ticks);

    /* HW kompatibilita - pouze MZ-800 ma konfigurovatelne HW experimenty */
#if MZARCH == 800
    snapshot_xml_open_element(w, "hw_compatibility");
    snapshot_xml_write_int(w, "mz800_hwcompat_allow_psg1",
                           (int)g_mzarch_main.mz800_hwcompat_allow_psg1);
    snapshot_xml_close_element(w); /* hw_compatibility */
#endif /* MZARCH == 800 */

    /* MZ-700 kompatibilní přepínač - jen MZ-800/MZ-1500;
     * MZ-700 nativní field mode_sw nemá. Název elementu switch700 zůstává
     * kvůli kompatibilitě snapshotů. */
#if MZARCH != 700
    snapshot_xml_write_int(w, "switch700",
                           (int)g_mzarch_main.mode_sw);
#endif

    snapshot_xml_close_element(w); /* mzarch_state */

    char *xml = snapshot_xml_writer_finish(w);
    en_SNAPSHOT_RESULT res = snapshot_io_write_xml(ctx->io, "hw/mzarch.xml", xml);
    g_free(xml);

    return res;
}

static en_SNAPSHOT_RESULT snap_mzarch_load(st_SNAPSHOT_CONTEXT *ctx)
{
    char *xml = NULL;
    en_SNAPSHOT_RESULT res = snapshot_io_read_xml(ctx->io, "hw/mzarch.xml", &xml);
    if (res != SNAPSHOT_OK) {
        SNAP_ERR("mzarch", "Cannot load hw/mzarch.xml");
        return res;
    }

    snapshot_xml_reader_t *r = snapshot_xml_reader_new(xml);
    g_free(xml);

    if (!r) {
        SNAP_ERR("mzarch", "Parse error in hw/mzarch.xml");
        return SNAPSHOT_ERR_XML_PARSE;
    }

    if (!snapshot_xml_enter_element(r, "mzarch_state")) {
        SNAP_ERR("mzarch", "Missing element mzarch_state");
        snapshot_xml_reader_free(r);
        return SNAPSHOT_ERR_XML_PARSE;
    }

    /* Hlavní stav emulátoru */
    {
        /* Oscilátor blikání kurzoru. Snapshot starší verze má jen čítač
         * snímků cursor_timer: převezme se z něj výstup (půlperioda 18
         * snímků PAL, 21 NTSC jako ve verzi 2.0.9), fáze uvnitř půlperiody
         * se nezachovává. Bez obou elementů zůstává stav z inicializace.
         * Čítač snímků se načítá vždy, patří do otisku stavu. */
        unsigned out = 0, reset = 0, legacy = 0;
        uint64_t flip = 0;
        const bool have_legacy = snapshot_xml_read_uint(r, "cursor_timer", &legacy);
        if (have_legacy) g_mzarch_main.cursor_timer = legacy;
        if (snapshot_xml_read_uint(r, "cursor556_out", &out) &&
            snapshot_xml_read_uint(r, "cursor556_reset", &reset) &&
            snapshot_xml_read_uint64(r, "cursor556_flip_total_ticks", &flip)) {
            g_mzarch_main.cursor556.reset = reset ? 1 : 0;
            g_mzarch_main.cursor556.out = (out && !reset) ? 1 : 0;
            g_mzarch_main.cursor556.flip_ticks = flip;
            /* Čas uvolnění nulování přibyl později; bez něj 0 (náběh bez zpoždění). */
            uint64_t release = 0;
            snapshot_xml_read_uint64(r, "cursor556_release_total_ticks", &release);
            g_mzarch_main.cursor556.release_ticks = release;
        } else if (have_legacy) {
            const unsigned half_frames = (CURSOR556_HALF_PERIOD_US / 1000 * VIDEO_SCREENS_PER_SEC + 500) / 1000;
            cursor556_set_legacy(&g_mzarch_main.cursor556, (legacy / half_frames) & 1);
        }
    }

    {
        uint16_t addr;
        if (snapshot_xml_read_hex16(r, "instruction_addr", &addr))
            g_mzarch_main.instruction_addr = addr;
    }

    snapshot_xml_read_int(r, "instruction_tstates", &g_mzarch_main.instruction_tstates);
    snapshot_xml_read_int(r, "instruction_insideop_sync_ticks",
                          &g_mzarch_main.instruction_insideop_sync_ticks);

    /* Datová sběrnice a PIO */
    {
        uint8_t dbus;
        if (snapshot_xml_read_hex8(r, "regDBUS_latch", &dbus))
            g_mzarch_main.regDBUS_latch = dbus;
    }

    snapshot_xml_read_int(r, "pio8255_ct53g7", &g_mzarch_main.pio8255_ct53g7);

    /* Event */
    if (snapshot_xml_enter_element(r, "event")) {
        int ev_name;
        if (snapshot_xml_read_int(r, "event_name", &ev_name))
            g_mzarch_main.event.event_name = (en_MZEVENT)ev_name;
        snapshot_xml_read_uint(r, "ticks", &g_mzarch_main.event.ticks);
        snapshot_xml_leave_element(r);
    }

    /* Číslo kroku a počet přijetí přerušení (od krokování zpět); starší
     * snapshot = 0. */
    g_mzarch_main.step_count = 0;
    snapshot_xml_read_uint64(r, "step_count", &g_mzarch_main.step_count);
    {
        unsigned acks = 0;
        snapshot_xml_read_uint(r, "int_ack_count", &acks);
        g_mzarch_main.int_ack_count = (uint32_t)acks;
    }

    /* Přerušení */
    snapshot_xml_read_uint(r, "interrupt", &g_mzarch_main.interrupt);
    /* od úpravy příjmu přerušení (2026-11); starší snapshot = 0, tedy žádost dávno platná */
    g_mzarch_main.interrupt_fall_check = false;
    g_mzarch_main.interrupt_rise_total_ticks = 0;
    snapshot_xml_read_uint64(r, "interrupt_rise_total_ticks", &g_mzarch_main.interrupt_rise_total_ticks);

    /* HW kompatibilita - pouze MZ-800 ma konfigurovatelne HW experimenty.
     * Klice mz800_hwcompat_mz700_pal_timing a mz800_hwcompat_mz700_fixed_e008
     * jsou v starsich snapshotech ignorovany (read_int vraci false). */
#if MZARCH == 800
    if (snapshot_xml_enter_element(r, "hw_compatibility")) {
        int val;
        /* allow_psg1 jen pro běh - INI hodnota se připne. */
        unsigned ini_allow_psg1 = (unsigned)g_mzarch_main.mz800_hwcompat_allow_psg1;
        if (snapshot_xml_read_int(r, "mz800_hwcompat_allow_psg1", &val))
            g_mzarch_main.mz800_hwcompat_allow_psg1 = (en_MZ800_HWCOMPAT_ALLOW_PSG1)val;
        snapshot_config_pin_ini_value("HWCOMPAT", "allow_psg1", ini_allow_psg1);
        snapshot_xml_leave_element(r);
    }
#endif /* MZARCH == 800 */

    /* MZ-700 kompatibilní přepínač - viz save block. */
#if MZARCH != 700
    {
        int val;
        /* Poloha přepínače jen pro běh - INI hodnota se připne (MZ-800). */
        unsigned ini_mode_sw = (unsigned)g_mzarch_main.mode_sw;
        if (snapshot_xml_read_int(r, "switch700", &val))
            g_mzarch_main.mode_sw = (val == MZ800_MODE_SW_MZ800) ? MZ800_MODE_SW_MZ800 : MZ800_MODE_SW_MZ700;
#if MZARCH == 800
        snapshot_config_pin_ini_value("MZ800", "mode_switch", ini_mode_sw);
#else
        (void)ini_mode_sw;
#endif
    }
#endif

    snapshot_xml_leave_element(r); /* mzarch_state */
    snapshot_xml_reader_free(r);

    return SNAPSHOT_OK;
}

void snap_mzarch_register(void)
{
    snapshot_register_component("mzarch",
                                SNAPSHOT_PRIORITY_HW_CORE,
                                snap_mzarch_save,
                                snap_mzarch_load,
                                false);
}
