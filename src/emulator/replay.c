/**
 * @file   replay.c
 * @brief  Záznam a přehrání vstupů - stavový automat, háčky emu vlákna
 *         a fronta požadavků (viz replay.h).
 *
 * Pořadí v bodě B_f (stejné při záznamu i přehrávání, jinak by se
 * přehrání rozjelo):
 *
 * | Krok | Záznam | Přehrávání |
 * |------|--------|------------|
 * | 1 | čekající reset -> reset, událost `b` | události `d` snímku, které drain nestihl |
 * | 2 | převzetí vstupů z UI (matice, VKBD, numerická klávesnice) | události `b` v pořadí souboru |
 * | 3 | čekající autotype -> start, událost `b` | zápis vstupů (matice, VKBD = 0FFh, joystick) |
 * | 4 | vzorek vstupů, změny jako události `b` | - |
 * | 5 | hash každých N snímků | porovnání hashe (mimo poslední snímek se závěrečným hashem) |
 * | 6 | (v pauze: zásahy `p`) | události `p`, pak konec, je-li to poslední snímek |
 *
 * Za krokem 5 (záznam) nebo 6 (přehrávání) se každých N snímků uloží
 * checkpoint (replay_ckpt.h); rewind a seek ho načtou v paused smyčce.
 *
 * Stav záznamu a přehrávání (s_rec, s_play, kurzory, checkpointy) patří emu
 * vláknu. Pod zámkem s_lock jsou jen fronta požadavků, kopie stavu pro
 * čtenáře a vstupy předávané z UI vlákna.
 */

#include <stdio.h>
#include <string.h>
#include <glib.h>

#include "replay.h"
#include "replay_format.h"
#include "replay_media.h"
#include "baseui/baseui.h"
#include "i18n.h"
#include "replay_ckpt.h"
#include "media_writes.h"
#include "device_request.h"
#include "state_rev.h"
#include "state_hash.h"
#include "emulator.h"
#include "cfgmain.h"
#include "mzarch/mzarch.h"
#if MZARCH == 800
#include "hw-generic/ramdisk/rrd.h"
#endif
#include "hw-generic/gdg/gdg.h"
#include "hw-generic/gdg/video.h"
#include "hw-generic/pio8255/pio8255.h"
#include "hw-generic/joy/joy.h"
#include "snapshot/snapshot.h"
#include "snapshot/snapshot_mgr.h"
#include "snapshot/snapshot_io.h"
#include "snapshot/snapshot_media.h"
#include "hw-generic/unicard/unicard.h"
#include "hw-generic/unicard/unicard_net_host.h"
#include "hw-generic/cmt/cmt.h"
#include "hw-generic/cmt/cmtext.h"
#include "hw-generic/cmt/cmtext_block.h"
#include "hw-generic/cmt/cmtext_container.h"
#include "hw-generic/cmt/cmt_tmz.h"
#include "hw-generic/cmt/cmt_request.h"
#include "hw-generic/devbus/devbus.h"

/** @brief Dopředná deklarace (definice u přehrání). */
static void replay_devbus_idle_text(char *buf, size_t size);
#include "automation.h"
#include "debugger/run_control/run_log.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
#include "debugger/dbgapi_cmdrq.h"
#include "debugger/replay_dbg.h"
#include "debugger/freeze/freeze.h"
#include "debugger/debugger.h"
#include "debugger/run_control/run_control.h"
#include "debugger/callstack.h"
#include "debugger/stack_history.h"
#include "debugger/timetravel/timetravel.h"
#include "debugger/bptmap.h"
#endif
#if HAVE_PIOZ80
#include "hw-generic/mz1p16/mz1p16_emu.h"
#endif


int g_replay_mode = REPLAY_MODE_OFF;
int g_replay_frame_hook = 0;

/** @brief Bit g_replay_frame_hook: záznam nebo přehrávání běží. */
#define REPLAY_HOOK_ACTIVE 1
/** @brief Bit g_replay_frame_hook: čeká požadavek. */
#define REPLAY_HOOK_REQUEST 2
/** @brief Bit g_replay_frame_hook: čeká operace kazety z UI (i mimo záznam). */
#define REPLAY_HOOK_UI 4
/** @brief Bit g_replay_frame_hook: osa historie běží, nebo se má přepočítat (replay_hist_wake()). */
#define REPLAY_HOOK_HIST 8


/** @brief Druh požadavku ve frontě. */
typedef enum en_REPLAY_REQ_KIND
{
    REPLAY_REQ_RECORD = 0, /**< Start záznamu. */
    REPLAY_REQ_PLAY,       /**< Start přehrávání. */
    REPLAY_REQ_STOP,       /**< Konec záznamu nebo přehrávání. */
    REPLAY_REQ_REWIND,     /**< Návrat na checkpoint (záznam i přehrávání). */
    REPLAY_REQ_SEEK,       /**< Skok přehrávání na snímek. */
    REPLAY_REQ_GOTO        /**< Skok přehrávání na čas (goto). */
} en_REPLAY_REQ_KIND;

/**
 * @brief Požadavek ve frontě (vlastní fronta, uvolní replay_req_free()).
 */
typedef struct st_REPLAY_REQ
{
    en_REPLAY_REQ_KIND kind;  /**< Druh. */
    uint32_t seq;             /**< Pořadové číslo (> 0). */
    char *path;               /**< Soubor (záznam, přehrání), jinak NULL. */
    char *description;        /**< Popis záznamu nebo NULL. */
    uint32_t hash_interval;   /**< Interval hashů (0 = výchozí). */
    bool pause_after_load;    /**< Přehrání: zůstat po načtení v pauze. */
    uint32_t frames;          /**< Rewind: o kolik snímků (0 = jeden checkpoint); seek: cílový snímek. */
    st_REPLAY_CKPT_CFG ckpt;  /**< Záznam, přehrání: nastavení checkpointů (< 0 = z INI). */
    uint64_t ticks;           /**< Goto: cílový čas v taktech GDG. */
    bool keep_bps;            /**< Goto: uživatelské breakpointy platí dál. */
    bool ckpt_at_target;      /**< Goto: checkpoint na hranici snímku seeku. */
    bool by_frame;            /**< Goto: cíl je snímek (frames) a takty od jeho začátku (frame_ticks), ne ticks. */
    uint32_t frame_ticks;     /**< Goto se snímkem: takty GDG od začátku snímku. */
} st_REPLAY_REQ;


/** @brief Zámek fronty, kopie stavu a vstupů z UI (statický GMutex, init netřeba). */
static GMutex s_lock;

/* ---- pod s_lock ---- */
static GQueue s_requests = G_QUEUE_INIT; /**< Fronta st_REPLAY_REQ *. */
static uint32_t s_request_seq = 0;       /**< Poslední přidělené číslo požadavku. */
static st_REPLAY_STATUS s_status;        /**< Kopie stavu pro čtenáře. */
static char s_refusal[REPLAY_STATUS_TEXT_MAX]; /**< Poslední odmítnutí příkazu. */
static uint8_t s_host_kbd[REPLAY_KBD_COLS];    /**< Poslední sken klávesnice z UI. */
static int s_host_joy_dev = -1;                /**< Joystick z numerické klávesnice (-1 = žádný). */
static uint8_t s_host_joy_state = 0xFF;        /**< Jeho stav. */
static uint8_t s_ui_vkbd[REPLAY_KBD_COLS];     /**< Matice okna VKBD během záznamu. */
static bool s_pending_reset = false;           /**< Reset čeká na hranici snímku. */
static bool s_pending_autotype = false;        /**< Autotype čeká na hranici snímku. */
static char *s_pending_autotype_text = NULL;   /**< Jeho text ("" = zastavit). */
static uint32_t s_pending_kd_ms = 0;           /**< Jeho doba stisku. */
static uint32_t s_pending_ku_ms = 0;           /**< Jeho doba uvolnění. */
static GQueue s_ui_cmt = G_QUEUE_INIT;          /**< Operace kazety z UI (st_REPLAY_UI_CMT *). */
static bool s_pending_delays = false;          /**< Mimo záznam: nové prodlevy autotype čekají na emu vlákno. */
static uint32_t s_pending_delay_kd_ms = 0;     /**< Jejich doba stisku. */
static uint32_t s_pending_delay_ku_ms = 0;     /**< Jejich doba uvolnění. */
static uint8_t s_off_vkbd_press[REPLAY_KBD_COLS];   /**< Mimo záznam: bity okna VKBD ke stisku (1 = stisknout). */
static uint8_t s_off_vkbd_release[REPLAY_KBD_COLS]; /**< Mimo záznam: bity okna VKBD k uvolnění (1 = uvolnit). */
static bool s_off_host_pending = false;             /**< Mimo záznam: sken klávesnice hostitele čeká na emu vlákno. */
static uint8_t s_off_host_kbd[REPLAY_KBD_COLS];     /**< Jeho matice (poslední sken). */
static int s_off_host_joy_dev = -1;                 /**< Jeho joystick z numerické klávesnice (-1 = žádný). */
static uint8_t s_off_host_joy_state = 0xFF;         /**< Stav toho joysticku. */

/** @brief Operace kazety z UI čekající na emu vlákno. */
typedef struct st_REPLAY_UI_CMT
{
    en_REPLAY_CMT_OP op;       /**< Operace. */
    int32_t arg;               /**< Hodnota. */
    char *path;                /**< Cesta (REPLAY_CMT_RECORD) nebo NULL. */
    st_REPLAY_CMT_GUARD guard; /**< Podmínky provedení (replay_host_cmt_guarded(); nulové = bez podmínek). */
} st_REPLAY_UI_CMT;

/* ---- emu vlákno ---- */
static st_REPLAY_DATA *s_rec = NULL;     /**< Probíhající záznam. */
static st_REPLAY_DATA *s_play = NULL;    /**< Přehrávaný záznam. */
static guint s_ev_cursor = 0;            /**< Další událost k přehrání. */
static guint s_hash_cursor = 0;          /**< Další řádek hashů k ověření. */
static uint64_t s_start_screens = 0;     /**< g_gdg.total_elapsed.screens při startu. */
static uint64_t s_boundary_ticks = 0;    /**< Čas GDG posledního bodu B_f (nebo startu). */
static uint32_t s_frame = 0;             /**< Snímek posledního bodu B_f. */
static uint8_t s_last_kbd[REPLAY_KBD_COLS]; /**< Záznam: poslední zapsaná matice. */
static uint8_t s_last_joy[REPLAY_JOY_PORTS]; /**< Záznam: poslední zapsaný stav joysticku. */
static uint8_t s_play_kbd[REPLAY_KBD_COLS];  /**< Přehrávání: aktuální matice. */
static uint8_t s_play_joy[REPLAY_JOY_PORTS]; /**< Přehrávání: aktuální stav joysticku. */
static uint8_t s_fed_kbd[REPLAY_KBD_COLS];   /**< Matice, kterou do `keyboard_matrix` naposledy zapsal záznam, osa nebo přehrávač. */
static uint8_t s_win_vkbd[REPLAY_KBD_COLS];  /**< Mimo záznam: klávesy ve `vkbd_matrix`, které drží okno VKBD (0 = drží); ostatní patří MCP a startu z kazety. */
static uint8_t s_hist_vkbd[REPLAY_KBD_COLS]; /**< `vkbd_matrix` při vstupu osy do minulosti (přehrávání ji maže). */
static bool s_deviated = false;          /**< Přehrávání odchýleno. */
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED /* čte a píše ji jen kód pro debugger */
static bool s_applying = false;          /**< Přehrávač právě provádí uloženou událost `dbg`. */
#endif
static bool s_resume_after_request = false; /**< Pauzu vyvolal požadavek - po vyřízení rozběhnout. */
static bool s_exit_at_end = false;       /**< --exit-at-replay-end. */
static bool s_rec_must_save = false;     /**< Neuložený záznam je chyba běhu (replay_set_record_must_save()). */
static bool s_rec_lost = false;          /**< Záznam se při zapnutém s_rec_must_save neuložil. */
static char *s_autotype_buf = NULL;      /**< Text autotype spuštěného záznamem / přehrávačem (žije, dokud ho nenahradí další). */
static uint64_t s_start_ticks = 0;       /**< gdg_get_total_ticks() při startu záznamu / přehrávání. */
static uint64_t s_start_step = 0;        /**< Číslo kroku (g_mzarch_main.step_count) při startu záznamu / přehrávání: začátek osy pro krok zpět. */
static bool s_ckpt_load_quiet_screen = false; /**< Načtení checkpointu bez překreslení obrazovky (krok zpět, replay_tt_load_at_or_before()). */
static GDateTime *s_rtc_base = NULL;     /**< Základ RTC (složky místního času jako UTC, bez pásma), NULL = hostitelský čas. */
static int64_t s_rtc_base_seconds = 0;   /**< s_rtc_base jako sekundy od 1970 bez pásma (replay_rtc_assign_base()); platí jen s s_rtc_base. */
static int32_t s_rtc_utc_offset = 0;     /**< Posun místního času hostitele proti UTC při vzniku s_rtc_base v s (UTC = s_rtc_base - posun); platí jen s s_rtc_base. */
static guint s_cmthack_cursor = 0;       /**< Přehrávání: další událost `cmthack` (podle pořadí, ne snímku). */
/** @brief Záznam: dosud zapsaná data sítě karty Unicard v bajtech (strop s_unet_limit). */
static uint64_t s_unet_bytes = 0;
/** @brief Záznam: strop dat sítě karty (REPLAY_UNICARD_NET_LIMIT, pro testy z prostředí). */
static uint64_t s_unet_limit = REPLAY_UNICARD_NET_LIMIT;
static int s_cmthack_count = 0;          /**< Záznam: počet výběrů CMT hacku (index slotu `cmthack.K`). */
static int s_record_count = 0;           /**< Přehrávání: počet nahrávání na kazetu (jméno dočasného souboru). */
static st_REPLAY_CKPT_RING s_ckpt;       /**< Checkpointy běžícího záznamu / přehrávání (capacity 0 = žádné). */
static uint32_t s_ckpt_interval = 0;     /**< Interval checkpointů ve snímcích, 0 = vypnuto. */
static bool s_seeking = false;           /**< Přehrávání dohrává na cíl seeku. */
static uint32_t s_seek_target = 0;       /**< Cílový snímek seeku. */
static bool s_seek_saved_max = false;    /**< MAX SPEED před seekem (po seeku vrátit). */
static bool s_goto_active = false;       /**< Goto běží (seek nebo dojetí na čas). */
static uint64_t s_goto_ticks = 0;        /**< Cílový čas goto (takty GDG). */
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED /* čte a píše ji jen kód pro debugger */
static bool s_goto_ckpt = false;         /**< Goto: checkpoint na hranici snímku seeku. */
#endif
static bool s_goto_saved_max = false;    /**< MAX SPEED před goto (po goto vrátit). */
static int32_t s_goto_seek_from = REPLAY_GOTO_FROM_NONE; /**< Odkud goto vyšlo (st_REPLAY_STATUS). */
static bool s_goto_ckpt_taken = false;   /**< Goto uložilo checkpoint v cílovém snímku. */
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED /* čte a píše ji jen kód pro debugger */
static bool s_goto_by_frame = false;     /**< Goto: cílový čas se teprve určí na hranici snímku s_goto_frame (pak false). */
#endif
static uint64_t s_goto_frame = 0;        /**< Goto se snímkem: cílový snímek (g_gdg.total_elapsed.screens). */
static uint32_t s_goto_frame_ticks = 0;  /**< Goto se snímkem: takty od začátku cílového snímku. */
static bool s_goto_frame_check = false;  /**< Goto se snímkem: po zastavení ověřit, že cílový takt ležel uvnitř snímku. */
static uint64_t s_goto_frame_start = 0;  /**< Goto se snímkem: absolutní čas začátku cílového snímku (platí při s_goto_frame_check). */
static bool s_goto_out_of_range = false; /**< Poslední goto se snímkem: cílový takt byl za koncem snímku (st_REPLAY_STATUS). */
static uint32_t s_start_frame_ticks = 0; /**< g_gdg.total_elapsed.ticks při startu záznamu / přehrávání. */
static uint64_t s_goto_run_seq = 0;      /**< Číslo běhu (run_log), který provádí poslední goto; 0 = žádné goto. */

static void replay_goto_finish(void);

/* ---- konfigurace (INI [REPLAY]) ---- */
static unsigned s_cfg_ckpt_interval = REPLAY_CKPT_DEFAULT_INTERVAL; /**< `checkpoint_interval`. */
static unsigned s_cfg_ckpt_count = REPLAY_CKPT_DEFAULT_COUNT;       /**< `checkpoint_count`. */
static unsigned s_cfg_ckpt_budget_mb = REPLAY_CKPT_DEFAULT_BUDGET_MB; /**< `checkpoint_budget_mb` (0 = bez stropu). */
static bool s_cfg_registered = false;    /**< Sekce [REPLAY] je zaregistrovaná. */
static int s_cfg_hist = REPLAY_HIST_DEBUGGER;                       /**< `history` (en_REPLAY_HIST_SETTING). */
static unsigned s_cfg_hist_budget_mb = REPLAY_CKPT_DEFAULT_BUDGET_MB; /**< `history_budget_mb`. */
static unsigned s_cfg_hist_interval = REPLAY_CKPT_DEFAULT_INTERVAL;   /**< `history_interval` (snímky). */

/* ---- režim historie (jen emu vlákno, kromě příznaků *_flag a s_hist_cut) ---- */
static bool s_hist_on = false;           /**< Osa historie běží: s_rec (live) nebo s_play (past) ukazuje na její data. */
static gint s_hist_on_flag = 0;          /**< Kopie s_hist_on pro jiná vlákna. */
static bool s_hist_past = false;         /**< Osa je v poloze past (s_play). */
static gint s_hist_past_flag = 0;        /**< Kopie s_hist_past pro jiná vlákna (replay_hist_in_past()). */
static gpointer s_hist_cut = NULL;       /**< Čekající řez (statický řetězec důvodu), NULL = žádný; atomicky. */
static const char *s_hist_begin_reason = "start"; /**< Důvod začátku aktuální osy. */
static const char *s_hist_off_reason = "disabled"; /**< Proč osa neběží. */
static uint32_t s_hist_media_writes = 0; /**< g_media_writes při startu osy (změna = řez media_written). */
static uint64_t s_hist_end_step = 0;     /**< Konec osy v poloze past: číslo kroku. */
static uint64_t s_hist_end_ticks = 0;    /**< Konec osy v poloze past: čas GDG. */
static uint32_t s_hist_end_frame = 0;    /**< Konec osy v poloze past: snímek. */
static bool s_hist_mcp = false;          /**< Osu zapnul klient MCP (history_config). */
static uint32_t s_hist_cuts = 0;         /**< Počet řezů od startu procesu. */
static uint32_t s_hist_crossings = 0;    /**< Počet přechodů vpřed přes měkkou hranici (E3b) od startu procesu. */
static uint32_t s_hist_drops = 0;        /**< Počet zahození historie zásahem v minulosti (st_REPLAY_HIST_STATUS.drops). */
static const char *s_hist_drop_reason = ""; /**< Důvod posledního zahození (statický řetězec). */
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED /* čte a píše ji jen kód pro debugger */
static const char *s_hist_dbg_cut = NULL; /**< Brána debuggeru: řez po provedení příkazu (důvod), NULL = žádný. */
#endif
static bool s_internal_reset = false;    /**< Reset provádí záznam nebo přehrávání (událost osy, ne řez). */

/**
 * @brief Osa řetězu historie (E3b), mimo aktuální osu.
 *
 * Aktuální osa žije v proměnných modulu (s_rec / s_play, s_ckpt, s_start_*,
 * s_hist_end_*); její položka v s_hist_axes je jen místo v pořadí a data
 * nenese. Ostatní osy jsou zmrazené (poloha past, konec známý): starší
 * končí měkkým řezem (`end_reason`), novější vznikly po návratu přes
 * hranici. Invariant: sousední osy navazují číslem kroku (`end_step`
 * starší == `begin` novější); vlastnictví `data`, `ckpt` a `rtc_base` má
 * položka, dokud ji replay_hist_load_axis() nepřevezme.
 */
typedef struct st_REPLAY_HIST_AXIS
{
    st_REPLAY_DATA *data;        /**< Vstupy osy (NULL u aktuální). */
    st_REPLAY_CKPT_RING ckpt;    /**< Checkpointy osy (prázdné u aktuální). */
    uint32_t ckpt_interval;      /**< Interval checkpointů. */
    uint64_t start_screens;      /**< s_start_screens. */
    uint64_t start_ticks;        /**< s_start_ticks. */
    uint64_t start_step;         /**< s_start_step. */
    uint32_t start_frame_ticks;  /**< s_start_frame_ticks. */
    GDateTime *rtc_base;         /**< s_rtc_base (vlastník). */
    int32_t rtc_utc_offset;      /**< s_rtc_utc_offset. */
    const char *begin_reason;    /**< Důvod začátku osy. */
    const char *end_reason;      /**< Měkký řez za osou ("state_changed"), u nejnovější "". */
    uint64_t end_step;           /**< Konec osy: číslo kroku. */
    uint64_t end_ticks;          /**< Konec osy: čas GDG. */
    uint32_t end_frame;          /**< Konec osy: snímek. */
    int cmthack_count;           /**< s_cmthack_count. */
    uint32_t id;                 /**< Pořadové číslo osy (replay_tt_axis_id()). */
} st_REPLAY_HIST_AXIS;

static GPtrArray *s_hist_axes = NULL;    /**< Řetěz os od nejstarší (st_REPLAY_HIST_AXIS *), NULL nebo 1 položka = bez řetězu. */
static guint s_hist_cur = 0;             /**< Index aktuální osy v s_hist_axes. */
static uint32_t s_hist_axis_seq = 0;     /**< Čítač id os. */
static uint32_t s_hist_cur_id = 0;       /**< Id aktuální osy. */
static bool s_hist_end_armed = false;    /**< Před rozběhem nastaveno zastavení na konci starší osy nebo v bodě odložení sítě karty (replay_hist_before_resume()). */
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED /* čte a píše ji jen kód pro debugger */
static int s_hist_saved_tmp_bp = -1;     /**< Dočasný breakpoint před rozběhem (obnoví se po přechodu vpřed). */
#endif
/**
 * @brief Krok zpět se sítí karty: číslo kroku, v němž vrstva hostitele odložila živý stav.
 *
 * Platí, dokud unicard_net_host_hist_parked(); bod odložení je konec
 * nejnovější osy v okamžiku odložení (replay_hist_net_park()).
 */
static uint64_t s_net_park_step = 0;
/** @brief Odložený živý stav sítě už nenaváže (novější osy zahozené, replay_hist_drop_newer()). */
static bool s_net_park_lost = false;
/** @brief Modul od posledního načtení checkpointu volal vrstvu v bodě odložení nebo za ním. */
static bool s_net_park_calls = false;

static void replay_hist_net_park(void);
static void replay_hist_net_leave_past(bool may_keep);

static guint replay_hist_axes_len(void);
static uint64_t replay_hist_axis_begin(guint i);


const char *replay_outcome_name(en_REPLAY_OUTCOME outcome)
{
    switch (outcome)
    {
        case REPLAY_OUTCOME_RECORDED: return "recorded";
        case REPLAY_OUTCOME_ENDED: return "ended";
        case REPLAY_OUTCOME_DESYNC: return "desync";
        case REPLAY_OUTCOME_STOPPED: return "stopped";
        case REPLAY_OUTCOME_ERROR: return "error";
        case REPLAY_OUTCOME_NONE:
        default: break;
    };
    return "none";
}


const char *replay_cmt_op_name(en_REPLAY_CMT_OP op)
{
    switch (op)
    {
        case REPLAY_CMT_PLAY: return "play";
        case REPLAY_CMT_PLAY_PAUSED: return "play_paused";
        case REPLAY_CMT_STOP: return "stop";
        case REPLAY_CMT_STOP_BUTTON: return "stop_button";
        case REPLAY_CMT_PAUSE: return "pause";
        case REPLAY_CMT_EJECT: return "eject";
        case REPLAY_CMT_SEEK: return "seek";
        case REPLAY_CMT_SELECT: return "select";
        case REPLAY_CMT_SELECT_FORCED: return "select_forced";
        case REPLAY_CMT_NEXT: return "next";
        case REPLAY_CMT_PREV: return "prev";
        case REPLAY_CMT_RECORD: return "record";
        case REPLAY_CMT_NEW_TAPE: return "new_tape";
        case REPLAY_CMT_POSITION: return "position";
        default: break;
    };
    return "unknown";
}


/** @brief Operace kazety podle jména, -1 = neznámá. */
static int replay_cmt_op_from_name(const char *name)
{
    for (int i = 0; name && i < REPLAY_CMT_OP_COUNT; i++)
    {
        if (strcmp(name, replay_cmt_op_name((en_REPLAY_CMT_OP)i)) == 0) return i;
    };
    return -1;
}


const char *replay_mode_name(en_REPLAY_MODE mode)
{
    switch (mode)
    {
        case REPLAY_MODE_RECORDING: return "recording";
        case REPLAY_MODE_PLAYING: return "playing";
        case REPLAY_MODE_OFF:
        default: break;
    };
    return "off";
}


bool replay_is_active(void)
{
    return g_atomic_int_get(&g_replay_mode) != REPLAY_MODE_OFF;
}


/**
 * @brief Zaregistruje sekci INI `[REPLAY]` (checkpointy), jen jednou.
 *
 * `checkpoint_interval` (snímky, 0 = vypnuto), `checkpoint_count`
 * (1 .. REPLAY_CKPT_MAX_COUNT) a `checkpoint_budget_mb` (MB, 0 = bez
 * stropu, nejvýš REPLAY_CKPT_MAX_BUDGET_MB); režim historie `history`
 * (OFF, DEBUGGER, ALWAYS), `history_budget_mb` a `history_interval`;
 * čísla v INI jsou hex jako všude v cfgfile.
 */
static void replay_cfg_init(void)
{
    if (s_cfg_registered || !g_cfgmain) return;
    s_cfg_registered = true;
    CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, "REPLAY");
    CFGELM *elm = cfgmodule_register_new_element(cmod, "checkpoint_interval", CFGENTYPE_UNSIGNED,
                                                 REPLAY_CKPT_DEFAULT_INTERVAL, 0, 0xFFFFFF);
    cfgelement_set_handlers(elm, (void *)&s_cfg_ckpt_interval, (void *)&s_cfg_ckpt_interval);
    elm = cfgmodule_register_new_element(cmod, "checkpoint_count", CFGENTYPE_UNSIGNED,
                                         REPLAY_CKPT_DEFAULT_COUNT, 1, REPLAY_CKPT_MAX_COUNT);
    cfgelement_set_handlers(elm, (void *)&s_cfg_ckpt_count, (void *)&s_cfg_ckpt_count);
    elm = cfgmodule_register_new_element(cmod, "checkpoint_budget_mb", CFGENTYPE_UNSIGNED,
                                         REPLAY_CKPT_DEFAULT_BUDGET_MB, 0, REPLAY_CKPT_MAX_BUDGET_MB);
    cfgelement_set_handlers(elm, (void *)&s_cfg_ckpt_budget_mb, (void *)&s_cfg_ckpt_budget_mb);
    elm = cfgmodule_register_new_element(cmod, "history", CFGENTYPE_KEYWORD, REPLAY_HIST_DEBUGGER,
                                         REPLAY_HIST_OFF, "OFF",
                                         REPLAY_HIST_DEBUGGER, "DEBUGGER",
                                         REPLAY_HIST_ALWAYS, "ALWAYS",
                                         -1);
    cfgelement_set_handlers(elm, (void *)&s_cfg_hist, (void *)&s_cfg_hist);
    elm = cfgmodule_register_new_element(cmod, "history_budget_mb", CFGENTYPE_UNSIGNED,
                                         REPLAY_CKPT_DEFAULT_BUDGET_MB, 1, REPLAY_CKPT_MAX_BUDGET_MB);
    cfgelement_set_handlers(elm, (void *)&s_cfg_hist_budget_mb, (void *)&s_cfg_hist_budget_mb);
    elm = cfgmodule_register_new_element(cmod, "history_interval", CFGENTYPE_UNSIGNED,
                                         REPLAY_CKPT_DEFAULT_INTERVAL, 1, 100000);
    cfgelement_set_handlers(elm, (void *)&s_cfg_hist_interval, (void *)&s_cfg_hist_interval);
    cfgmodule_parse(cmod);
    cfgmodule_propagate(cmod);
}


void replay_init(void)
{
    memset(&s_status, 0, sizeof(s_status));
    memset(s_ui_vkbd, 0xFF, sizeof(s_ui_vkbd));
    memset(s_win_vkbd, 0xFF, sizeof(s_win_vkbd));
    memset(s_hist_vkbd, 0xFF, sizeof(s_hist_vkbd));
    memset(s_fed_kbd, 0xFF, sizeof(s_fed_kbd));
    memset(s_host_kbd, 0xFF, sizeof(s_host_kbd));
    replay_cfg_init();
    replay_hist_wake();
}


void replay_set_exit_at_end(bool enable)
{
    s_exit_at_end = enable;
}


void replay_set_record_must_save(bool enable)
{
    s_rec_must_save = enable;
}


void replay_take_refusal(char *out, size_t size)
{
    if (!out || !size) return;
    g_mutex_lock(&s_lock);
    g_strlcpy(out, s_refusal, size);
    s_refusal[0] = '\0';
    g_mutex_unlock(&s_lock);
}


uint32_t replay_current_frame(void)
{
    return (uint32_t)((uint64_t)g_gdg.total_elapsed.screens - s_start_screens);
}


bool replay_paused_at_boundary(void)
{
    return EMULATOR_TEST_PAUSED && gdg_get_total_ticks() == s_boundary_ticks;
}


/**
 * @brief Vymění základ RTC a spočítá jeho sekundy pro replay_rtc_seconds().
 * @param base Nový základ (vlastnictví přechází na modul), NULL = žádný; dosavadní se uvolní.
 */
static void replay_rtc_assign_base(GDateTime *base)
{
    if (s_rtc_base) g_date_time_unref(s_rtc_base);
    s_rtc_base_seconds = base ? g_date_time_to_unix(base) : 0;
    s_rtc_base = base;
}


/**
 * @brief Nastaví základ RTC z textu `YYYY-MM-DDTHH:MM:SS` (NULL / neplatný = žádný).
 *
 * Složky se uloží jako UTC: přičtení emulovaného času pak nezávisí na
 * pásmu ani letním čase hostitele.
 * @param text Místní čas hostitele při startu.
 * @param utc_offset Posun místního času hostitele proti UTC v tomtéž okamžiku v s
 *        (replay_rtc_utc_now()); 0 u záznamu bez klíče `rtc_utc_offset`.
 */
static void replay_rtc_set_base(const char *text, int32_t utc_offset)
{
    replay_rtc_assign_base(NULL);
    s_rtc_utc_offset = utc_offset;
    int y, mo, d, h, mi, se;
    if (text && sscanf(text, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &se) == 6)
    {
        replay_rtc_assign_base(g_date_time_new_utc(y, mo, d, h, mi, (gdouble)se));
    };
}


bool replay_rtc_now(int *year, int *month, int *day, int *hour, int *min, int *sec)
{
    if (!s_rtc_base || (!s_rec && !s_play)) return false;
    uint64_t elapsed = (gdg_get_total_ticks() - s_start_ticks) / (uint64_t)GDGCLK_BASE;
    GDateTime *t = g_date_time_add_seconds(s_rtc_base, (gdouble)elapsed);
    if (!t) return false;
    *year = g_date_time_get_year(t);
    *month = g_date_time_get_month(t);
    *day = g_date_time_get_day_of_month(t);
    *hour = g_date_time_get_hour(t);
    *min = g_date_time_get_minute(t);
    *sec = g_date_time_get_second(t);
    g_date_time_unref(t);
    return true;
}


bool replay_rtc_seconds(int64_t *seconds)
{
    if (!s_rtc_base || (!s_rec && !s_play)) return false;
    const uint64_t ticks = gdg_get_total_ticks();
    if (ticks < s_start_ticks) return false;
    *seconds = s_rtc_base_seconds + (int64_t)((ticks - s_start_ticks) / (uint64_t)GDGCLK_BASE);
    return true;
}


bool replay_rtc_utc_now(int64_t *unix_s)
{
    if (!s_rtc_base || (!s_rec && !s_play)) return false;
    uint64_t elapsed = (gdg_get_total_ticks() - s_start_ticks) / (uint64_t)GDGCLK_BASE;
    *unix_s = g_date_time_to_unix(s_rtc_base) - (int64_t)s_rtc_utc_offset + (int64_t)elapsed;
    return true;
}


/* ================================================================
 * Stav pro čtenáře
 * ================================================================ */

/** @brief Nastaví režim a bit 0 příznaku háčku (emu vlákno). */
static void replay_set_mode(en_REPLAY_MODE mode)
{
    g_atomic_int_set(&g_replay_mode, (int)mode);
    if (mode != REPLAY_MODE_OFF) g_atomic_int_or((guint *)&g_replay_frame_hook, REPLAY_HOOK_ACTIVE);
    else g_atomic_int_and((guint *)&g_replay_frame_hook, ~(guint)REPLAY_HOOK_ACTIVE);
}


/** @brief Zapíše průběžný stav (režim, snímek, počty) do kopie pro čtenáře. */
static void replay_publish(void)
{
    /* Osa historie se v polích záznamu a přehrávání neukazuje (st_REPLAY_STATUS::hist). */
    const st_REPLAY_DATA *d = s_hist_on ? NULL : (s_rec ? s_rec : s_play);
    const st_REPLAY_DATA *h = s_hist_on ? (s_rec ? s_rec : s_play) : NULL;
    const st_REPLAY_DATA *rec = s_hist_on ? NULL : s_rec;
    const st_REPLAY_DATA *play = s_hist_on ? NULL : s_play;
    g_mutex_lock(&s_lock);
    s_status.mode = (en_REPLAY_MODE)g_replay_mode;
    s_status.frame = s_frame;
    /* Délka zůstane po konci přehrávání (výsledek, result.json); nový
     * záznam ji vynuluje. */
    if (play) s_status.frames = play->frames;
    else if (rec) s_status.frames = 0;
    s_status.events = d ? (play ? s_ev_cursor : d->events->len) : 0;
    s_status.hashes = d ? (play ? s_hash_cursor : d->hashes->len) : 0;
    s_status.hash_interval = d ? d->hash_interval : 0;
    s_status.warnings = d ? d->warnings->len : 0;
    s_status.deviated = play ? s_deviated : false;
    s_status.checkpoint_interval = d ? s_ckpt_interval : 0;
    uint32_t nshort = 0;
    for (guint i = 0; i < s_ckpt.count; i++)
    {
        if (replay_ckpt_ring_get(&s_ckpt, i)->flags & REPLAY_CKPT_F_SHORT) nshort++;
    };
    const st_REPLAY_CKPT *first = d ? replay_ckpt_ring_get(&s_ckpt, 0) : NULL;
    const st_REPLAY_CKPT *last = (d && s_ckpt.count) ? replay_ckpt_ring_get(&s_ckpt, s_ckpt.count - 1) : NULL;
    s_status.checkpoint_capacity = d ? s_ckpt.capacity : 0;
    s_status.checkpoints = d ? s_ckpt.count : 0;
    s_status.checkpoint_first = first ? first->frame : 0;
    s_status.checkpoint_last = last ? last->frame : 0;
    s_status.checkpoint_bytes = d ? replay_ckpt_ring_total_bytes(&s_ckpt) : 0;
    s_status.checkpoint_budget = d ? s_ckpt.budget : 0;
    s_status.checkpoint_short = d ? nshort : 0;
    if (rec) s_status.rerecord_count = rec->rerecord_count;
    else if (play) s_status.rerecord_count = play->rerecord_count;

    st_REPLAY_HIST_STATUS *hs = &s_status.hist;
    hs->setting = s_cfg_hist;
    hs->mcp_enabled = s_hist_mcp;
    hs->active = (h != NULL);
    hs->past = h && s_hist_past;
    hs->at_end = h && (!s_hist_past || g_mzarch_main.step_count >= s_hist_end_step);
    g_strlcpy(hs->reason, h ? "" : s_hist_off_reason, sizeof(hs->reason));
    g_strlcpy(hs->begin_reason, h ? s_hist_begin_reason : "", sizeof(hs->begin_reason));
    hs->begin_step = (h && s_ckpt.count) ? replay_ckpt_ring_get(&s_ckpt, 0)->step : (h ? s_start_step : 0);
    hs->begin_ticks = (h && s_ckpt.count) ? replay_ckpt_ring_get(&s_ckpt, 0)->ticks : (h ? s_start_ticks : 0);
    hs->begin_frame = (h && s_ckpt.count) ? replay_ckpt_ring_get(&s_ckpt, 0)->frame : 0;
    hs->end_step = h ? (s_hist_past ? s_hist_end_step : g_mzarch_main.step_count) : 0;
    hs->end_ticks = h ? (s_hist_past ? s_hist_end_ticks : gdg_get_total_ticks()) : 0;
    hs->end_frame = h ? (s_hist_past ? s_hist_end_frame : replay_current_frame()) : 0;
    hs->interval = h ? s_ckpt_interval : s_cfg_hist_interval;
    hs->checkpoints = h ? s_ckpt.count : 0;
    hs->checkpoint_short = h ? nshort : 0;
    hs->bytes = h ? replay_ckpt_ring_total_bytes(&s_ckpt) : 0;
    hs->budget = h ? s_ckpt.budget : (uint64_t)s_cfg_hist_budget_mb * 1024u * 1024u;
    hs->events = h ? h->events->len : 0;
    hs->cuts = s_hist_cuts;
    hs->drops = s_hist_drops;
    hs->crossings = s_hist_crossings;
    hs->axes = 0;
    hs->axis_index = 0;
    hs->chain_begin_step = hs->begin_step;
    hs->chain_end_step = hs->end_step;
    if (h && s_hist_axes && s_hist_axes->len > 1)
    {
        hs->chain_begin_step = replay_hist_axis_begin(0);
        if (s_hist_cur + 1 < s_hist_axes->len)
            hs->chain_end_step = ((const st_REPLAY_HIST_AXIS *)g_ptr_array_index(s_hist_axes, s_hist_axes->len - 1))->end_step;
    };
    if (h)
    {
        const guint n = replay_hist_axes_len();
        hs->axes = n;
        hs->axis_index = s_hist_axes ? s_hist_cur : 0;
        for (guint i = 0; i < n && i < REPLAY_HIST_AXES_MAX; i++)
        {
            st_REPLAY_HIST_AXIS_INFO *ai = &hs->axis[i];
            const bool cur = !s_hist_axes || i == s_hist_cur;
            const st_REPLAY_HIST_AXIS *a = cur ? NULL : (const st_REPLAY_HIST_AXIS *)g_ptr_array_index(s_hist_axes, i);
            ai->begin_step = replay_hist_axis_begin(i);
            ai->end_step = cur ? hs->end_step : a->end_step;
            g_strlcpy(ai->begin_reason, cur ? s_hist_begin_reason : (a->begin_reason ? a->begin_reason : ""),
                      sizeof(ai->begin_reason));
            const char *er = "";
            if (s_hist_axes && i + 1 < s_hist_axes->len)
            {
                /* hranice za osou: důvod začátku následující osy */
                const st_REPLAY_HIST_AXIS *nx = (const st_REPLAY_HIST_AXIS *)g_ptr_array_index(s_hist_axes, i + 1);
                er = (i + 1 == s_hist_cur) ? s_hist_begin_reason : (nx->begin_reason ? nx->begin_reason : "");
            };
            g_strlcpy(ai->end_reason, er, sizeof(ai->end_reason));
        };
    };
    g_strlcpy(hs->drop_reason, s_hist_drop_reason, sizeof(hs->drop_reason));
    s_status.seeking = s_seeking;
    s_status.seek_target = s_seeking ? s_seek_target : 0;
    s_status.goto_active = s_goto_active;
    s_status.goto_target = s_goto_ticks;
    s_status.goto_seek_from = s_goto_seek_from;
    s_status.goto_checkpoint = s_goto_ckpt_taken;
    s_status.goto_out_of_range = s_goto_out_of_range;
    g_mutex_unlock(&s_lock);
}


/** @brief Zapíše výsledek skončeného záznamu / přehrávání; @p left = co zůstalo jinak než před přehráváním, NULL = nic. */
static void replay_publish_outcome(en_REPLAY_OUTCOME outcome, uint32_t frame, const char *message,
                                   const char *desync_parts, const st_REPLAY_LEFTOVER *left)
{
    g_mutex_lock(&s_lock);
    s_status.outcome = outcome;
    s_status.outcome_frame = frame;
    g_strlcpy(s_status.outcome_message, message ? message : "", sizeof(s_status.outcome_message));
    g_strlcpy(s_status.desync_parts, desync_parts ? desync_parts : "", sizeof(s_status.desync_parts));
    s_status.leftover = left ? *left : (st_REPLAY_LEFTOVER){ false, false };
    g_mutex_unlock(&s_lock);
    fprintf(stderr, "[REPLAY] %s at frame %u%s%s\n", replay_outcome_name(outcome), frame,
            (message && message[0]) ? ": " : "", message ? message : "");
}


void replay_get_status(st_REPLAY_STATUS *out)
{
    if (!out) return;
    g_mutex_lock(&s_lock);
    *out = s_status;
    g_mutex_unlock(&s_lock);
}


/* ================================================================
 * Požadavky
 * ================================================================ */

/** @brief Uvolní požadavek. */
static void replay_req_free(st_REPLAY_REQ *r)
{
    if (!r) return;
    g_free(r->path);
    g_free(r->description);
    g_free(r);
}


/** @brief Zařadí požadavek a vrátí jeho číslo. */
static uint32_t replay_enqueue(st_REPLAY_REQ *r)
{
    g_mutex_lock(&s_lock);
    r->seq = ++s_request_seq;
    if (r->seq == 0) r->seq = ++s_request_seq;
    g_queue_push_tail(&s_requests, r);
    g_atomic_int_or((guint *)&g_replay_frame_hook, REPLAY_HOOK_REQUEST);
    uint32_t seq = r->seq;
    g_mutex_unlock(&s_lock);
    return seq;
}


/** @brief Nastavení checkpointů do požadavku (NULL = vše z INI). */
static void replay_req_set_ckpt(st_REPLAY_REQ *r, const st_REPLAY_CKPT_CFG *ckpt)
{
    r->ckpt.interval = ckpt ? ckpt->interval : -1;
    r->ckpt.count = ckpt ? ckpt->count : -1;
    r->ckpt.budget_mb = ckpt ? ckpt->budget_mb : -1;
}


uint32_t replay_request_record_ex(const char *path, uint32_t hash_interval, const char *description,
                                  const st_REPLAY_CKPT_CFG *ckpt)
{
    st_REPLAY_REQ *r = g_new0(st_REPLAY_REQ, 1);
    r->kind = REPLAY_REQ_RECORD;
    r->path = g_strdup(path);
    r->description = g_strdup(description);
    r->hash_interval = hash_interval;
    replay_req_set_ckpt(r, ckpt);
    return replay_enqueue(r);
}


uint32_t replay_request_record(const char *path, uint32_t hash_interval, const char *description)
{
    return replay_request_record_ex(path, hash_interval, description, NULL);
}


uint32_t replay_request_play_ex(const char *path, bool pause_after_load, const st_REPLAY_CKPT_CFG *ckpt)
{
    st_REPLAY_REQ *r = g_new0(st_REPLAY_REQ, 1);
    r->kind = REPLAY_REQ_PLAY;
    r->path = g_strdup(path);
    r->pause_after_load = pause_after_load;
    replay_req_set_ckpt(r, ckpt);
    return replay_enqueue(r);
}


uint32_t replay_request_play(const char *path, bool pause_after_load)
{
    return replay_request_play_ex(path, pause_after_load, NULL);
}


uint32_t replay_request_rewind(uint32_t frames)
{
    st_REPLAY_REQ *r = g_new0(st_REPLAY_REQ, 1);
    r->kind = REPLAY_REQ_REWIND;
    r->frames = frames;
    return replay_enqueue(r);
}


uint32_t replay_request_seek(uint32_t frame)
{
    st_REPLAY_REQ *r = g_new0(st_REPLAY_REQ, 1);
    r->kind = REPLAY_REQ_SEEK;
    r->frames = frame;
    return replay_enqueue(r);
}


uint32_t replay_request_goto(uint64_t ticks, bool keep_breakpoints, bool checkpoint_at_target)
{
    st_REPLAY_REQ *r = g_new0(st_REPLAY_REQ, 1);
    r->kind = REPLAY_REQ_GOTO;
    r->ticks = ticks;
    r->keep_bps = keep_breakpoints;
    r->ckpt_at_target = checkpoint_at_target;
    return replay_enqueue(r);
}


uint32_t replay_request_goto_frame(uint32_t frame, uint32_t frame_ticks, bool keep_breakpoints,
                                   bool checkpoint_at_target)
{
    st_REPLAY_REQ *r = g_new0(st_REPLAY_REQ, 1);
    r->kind = REPLAY_REQ_GOTO;
    r->by_frame = true;
    r->frames = frame;
    r->frame_ticks = frame_ticks;
    r->keep_bps = keep_breakpoints;
    r->ckpt_at_target = checkpoint_at_target;
    return replay_enqueue(r);
}


uint32_t replay_request_stop(void)
{
    st_REPLAY_REQ *r = g_new0(st_REPLAY_REQ, 1);
    r->kind = REPLAY_REQ_STOP;
    return replay_enqueue(r);
}


bool replay_wait_request(uint32_t seq, int timeout_ms)
{
    gint64 deadline = g_get_monotonic_time() + (gint64)timeout_ms * 1000;
    while (1)
    {
        g_mutex_lock(&s_lock);
        bool done = (s_status.request_done >= seq);
        g_mutex_unlock(&s_lock);
        if (done) return true;
        if (g_get_monotonic_time() >= deadline) return false;
        g_usleep(2000);
    };
}


/** @brief Zapíše výsledek vyřízeného požadavku. */
static void replay_request_done(uint32_t seq, bool ok, const char *message)
{
    g_mutex_lock(&s_lock);
    s_status.request_done = seq;
    s_status.request_ok = ok;
    g_strlcpy(s_status.request_message, message ? message : "", sizeof(s_status.request_message));
    g_mutex_unlock(&s_lock);
    if (!ok) fprintf(stderr, "[REPLAY] request failed: %s\n", message ? message : "?");
}


/** @brief Vyzvedne další požadavek (nebo NULL) a při prázdné frontě shodí bit 1. */
static st_REPLAY_REQ *replay_dequeue(void)
{
    g_mutex_lock(&s_lock);
    st_REPLAY_REQ *r = (st_REPLAY_REQ *)g_queue_pop_head(&s_requests);
    if (g_queue_is_empty(&s_requests))
    {
        g_atomic_int_and((guint *)&g_replay_frame_hook, ~(guint)REPLAY_HOOK_REQUEST);
    };
    g_mutex_unlock(&s_lock);
    return r;
}


/** @brief true = ve frontě je požadavek (bez vyzvednutí). */
static bool replay_have_request(void)
{
    return (g_atomic_int_get(&g_replay_frame_hook) & REPLAY_HOOK_REQUEST) != 0;
}


/** @brief true = první čekající požadavek je STOP. */
static bool replay_head_is_stop(void)
{
    g_mutex_lock(&s_lock);
    st_REPLAY_REQ *r = (st_REPLAY_REQ *)g_queue_peek_head(&s_requests);
    bool stop = r && r->kind == REPLAY_REQ_STOP;
    g_mutex_unlock(&s_lock);
    return stop;
}


/* ================================================================
 * Společné operace se stavem stroje (emu vlákno)
 * ================================================================ */

/**
 * @brief Zámek životnosti s_autotype_buf vůči čtení z UI (replay_autotype_peek_rest()).
 *
 * Emu vlákno ho drží jen při výměně textu, UI při kopii zbytku.
 */
static GMutex s_autotype_lock;


/** @brief Spustí (text neprázdný) nebo zastaví ("" / NULL) autotype s kopií textu. */
static void replay_apply_autotype(const char *text, uint32_t kd_ms, uint32_t ku_ms)
{
    if (!text || !text[0])
    {
        pio8255_set_autotype(NULL);
        return;
    };
    /* Předchozí text může autotype ještě číst - nahradit až po přepnutí. */
    char *copy = g_strdup(text);
    g_mutex_lock(&s_autotype_lock);
    char *old = s_autotype_buf;
    s_autotype_buf = copy;
    pio8255_autotype_set_key_down_ms((double)kd_ms);
    pio8255_autotype_set_key_up_ms((double)ku_ms);
    pio8255_set_autotype(s_autotype_buf);
    g_mutex_unlock(&s_autotype_lock);
    g_free(old);
}


bool replay_autotype_peek_rest(char *buf, size_t size)
{
    if (!buf || size == 0) return false;
    buf[0] = '\0';
    int gen, done_gen, typed;
    g_mutex_lock(&s_autotype_lock);
    pio8255_autotype_progress(&gen, &done_gen, &typed);
    bool running = (gen != done_gen) && (s_autotype_buf != NULL);
    if (running)
    {
        size_t len = strlen(s_autotype_buf);
        size_t off = (typed < 0) ? 0 : (size_t)typed;
        if (off > len) off = len;
        g_strlcpy(buf, s_autotype_buf + off, size);
    };
    g_mutex_unlock(&s_autotype_lock);
    return running;
}


/**
 * @brief Komponenty snapshotu, ze kterých se počítá část `periph`.
 *
 * Jen stav čipů a řadičů, který načtení snapshotu obnoví celý; pole
 * řízení emulátoru a průběhu vykreslení (plánovaná událost `mzarch`, stav
 * renderování `gdg`) handlery při hashi vynechají (`for_hash`, viz
 * snapshot_hash_components()): bez toho se záznam s pauzou po run(frames)
 * rozjel na snímku pauzy a na závěrečném hashi (změřeno). Vynechané
 * komponenty: `ide8` (cesta k obrazu, při přehrání dočasná kopie, načtení ji
 * neobnoví), `unicard` (pracovní adresář hostitele; blok stavu modulu
 * firmwaru je v otisku stroje jako část `unicard`, v hashi záznamů ne, aby se
 * starší záznamy .mzr dál ověřily), `cmt` (jméno souboru
 * pásky), paměti a CPU a zvuk, video a obraz (stav výstupu hostitele, ne
 * stroje). `fdc` a `qdisk` cestu k obrazu zapisují, načtení snapshotu ji
 * ale obnoví, takže se při přehrání shoduje.
 *
 * Známá mezera (N68): části `ram` a `memext` (state_hash.h) hashují jen
 * obsah RAM, ne mapování. Komponenty `memory` (mapa `g_memory.map`),
 * `memext` (mapa a konfigurace MemExt), `ramdisk` a `hwconfig` nepokrývá
 * žádná část, takže rozjetí jen v bankování se pozná až podle dalšího
 * průběhu. Seznam se kvůli ověření starších záznamů `.mzr` nemění; otisk
 * stroje (machine_hash.h) ho sdílí a mapování pokrývá vlastní částí
 * `memmap`.
 *
 * Komponenta `devbus` (jen MZ-700, volitelná zařízení) v seznamu je
 * kompatibilní: bez připojeného zařízení nezapíše nic, hash i otisk se
 * proti starším záznamům nemění; s připojeným zařízením zahrnou jeho stav.
 * Stejně `qdisk`: stav stopy (`track_io`) zapíše do hashe jen se stopou QDF
 * v mechanice (snap_qdisk.c), hash s obrazem MZQ se nemění.
 * Stejně `gide`: bez připojené karty nezapíše nic (snap_gide.c). Na rozdíl od
 * `ide8` v hashi být může, protože do něj cestu obrazu nepíše a načtení obnoví
 * všechno ostatní.
 */
static const char *const s_periph_components[] = {
    "mzarch", "ctc8253", "pio8255", "pioz80", "psg", "gdg", "vramctrl", "fdc", "qdisk",
#if MZARCH == 700
    /* Volitelná zařízení devbus: bez připojeného zařízení komponenta nic
     * nezapíše, takže hash proti starším záznamům .mzr zůstává shodný
     * (test devbus_snapshot, test_hash_compat). */
    "devbus",
#endif
#if CFG_HWEXT_HAVE_GIDE
    /* Jen s připojenou kartou (test snapshot-gide, test_absent_when_disconnected). */
    "gide",
#endif
};


const char *const *replay_periph_components(size_t *out_count)
{
    *out_count = G_N_ELEMENTS(s_periph_components);
    return s_periph_components;
}


/** @brief Hash všech částí do řádku (chybějící část = ""). */
static void replay_compute_hash(st_REPLAY_HASH_ROW *row, uint32_t frame)
{
    /* Části ze state_hash (pořadí en_REPLAY_HASH_PART od CPU po PCG). */
    static const en_STATE_HASH_PART map[REPLAY_HASH_PCG + 1] = {
        [REPLAY_HASH_CPU] = STATE_HASH_CPU,
        [REPLAY_HASH_RAM] = STATE_HASH_RAM,
        [REPLAY_HASH_MEMEXT] = STATE_HASH_MEMEXT,
        [REPLAY_HASH_VRAM] = STATE_HASH_VRAM,
        [REPLAY_HASH_PCG] = STATE_HASH_PCG,
    };
    memset(row, 0, sizeof(*row));
    row->frame = frame;
    row->ticks = gdg_get_total_ticks();
    for (int p = 0; p <= REPLAY_HASH_PCG; p++)
    {
        if (!state_hash_part(map[p], row->part[p])) row->part[p][0] = '\0';
    };
    if (snapshot_hash_components(s_periph_components, G_N_ELEMENTS(s_periph_components),
                                 row->part[REPLAY_HASH_PERIPH], sizeof(row->part[REPLAY_HASH_PERIPH])) != SNAPSHOT_OK)
    {
        row->part[REPLAY_HASH_PERIPH][0] = '\0';
    };
}


/**
 * @brief Začátek / konec záznamu nebo přehrání pro joystick.
 *
 * Při aktivním replay čte joy_read_byte() port typu JOYSTICK ze
 * `g_joy.dev[].state` (joy_host_latch()), který záznam jednou za snímek
 * naplní ze SDL a přehrání z událostí.
 */
static void replay_joy_latch(bool on)
{
#ifdef HAVE_JOY
    joy_host_latch(on);
#else
    (void)on;
#endif
}


/** @brief Záznam: stav portů typu JOYSTICK ze SDL (jednou za snímek, krok 2 B_f). */
static void replay_rec_sample_host_joystick(void)
{
#ifdef HAVE_JOY
    for (int d = 0; d < JOY_DEVID_COUNT; d++)
    {
        if (g_joy.dev[d].type == JOY_TYPE_JOYSTICK) g_joy.dev[d].state = joy_host_scan((en_JOY_DEVID)d);
    };
#endif
}


/** @brief Aktuální výsledná matice klávesnice (`keyboard_matrix & vkbd_matrix`). */
static void replay_effective_kbd(uint8_t *out)
{
    for (int i = 0; i < REPLAY_KBD_COLS; i++)
    {
        out[i] = g_pio8255.keyboard_matrix[i] & g_pio8255.vkbd_matrix[i];
    };
}


/* ================================================================
 * Checkpointy (emu vlákno)
 * ================================================================ */

/**
 * @brief Založí buffer checkpointů podle požadavku (záporné hodnoty z INI).
 * @post `s_ckpt` je prázdný a inicializovaný, `s_ckpt_interval` nastavený.
 */
static void replay_ckpt_begin(const st_REPLAY_CKPT_CFG *cfg)
{
    replay_ckpt_ring_free(&s_ckpt);
    int interval = (cfg && cfg->interval >= 0) ? cfg->interval : (int)s_cfg_ckpt_interval;
    int count = (cfg && cfg->count >= 0) ? cfg->count : (int)s_cfg_ckpt_count;
    unsigned budget_mb = (cfg && cfg->budget_mb > 0) ? (unsigned)cfg->budget_mb : s_cfg_ckpt_budget_mb;
    if (budget_mb > REPLAY_CKPT_MAX_BUDGET_MB) budget_mb = REPLAY_CKPT_MAX_BUDGET_MB;
    s_ckpt_interval = (uint32_t)(interval > 0 ? interval : 0);
    replay_ckpt_ring_init(&s_ckpt, (guint)(count > 0 ? count : 1));
    replay_ckpt_ring_set_limits(&s_ckpt, (size_t)budget_mb * 1024u * 1024u, REPLAY_CKPT_DENSE);
}


/** @brief Uvolní checkpointy (konec záznamu / přehrávání). */
static void replay_ckpt_end(void)
{
    replay_ckpt_ring_free(&s_ckpt);
    s_ckpt_interval = 0;
}


/**
 * @brief Nejvyšší velikost bufferu hran nahrávání, který checkpoint zkopíruje (bajty).
 *
 * Buffer roste o 4 B na úsek signálu. Změřeno (test_cmt_tmz, signál ROM
 * SAVE z mztape, MZ-800, 1:1): MZF s tělem 256 B = 81 256 úseků = 325 KB,
 * většinu dělají mezery (tape mark, gap). Odhad (hypotéza, 36 úseků na
 * bajt: 9 pulzů, 2 úseky, 2 kopie) dává mez 1 MB kolem těla 5 KB; SAVE
 * programu 32 KB přes 4 MB. Checkpoint během delšího nahrávání se proto
 * vynechá (replay_ckpt_take_ex()), kratší si kopii nese v paměti (do
 * souboru snapshotu se buffer nikdy neukládá).
 */
#define REPLAY_CKPT_RECORD_MAX_BYTES (1024u * 1024u)

/** @brief Účinná mez kopie bufferu hran v checkpointu (REPLAY_CKPT_RECORD_MAX_BYTES, v testech menší). */
static size_t s_ckpt_record_max = REPLAY_CKPT_RECORD_MAX_BYTES;

#ifdef MZTEST_HEADLESS
void replay_test_set_ckpt_record_max(size_t max_bytes)
{
    s_ckpt_record_max = max_bytes ? max_bytes : REPLAY_CKPT_RECORD_MAX_BYTES;
}


static void replay_ui_hook_refresh_locked(void);

bool replay_test_take_ui_cmt_guard(en_REPLAY_CMT_OP *op, int32_t *arg, st_REPLAY_CMT_GUARD *guard)
{
    g_mutex_lock(&s_lock);
    st_REPLAY_UI_CMT *u = (st_REPLAY_UI_CMT *)g_queue_pop_head(&s_ui_cmt);
    replay_ui_hook_refresh_locked();
    g_mutex_unlock(&s_lock);
    if (!u) return false;
    if (op) *op = u->op;
    if (arg) *arg = u->arg;
    if (guard) *guard = u->guard;
    g_free(u->path);
    g_free(u);
    return true;
}


bool replay_test_take_ui_cmt(en_REPLAY_CMT_OP *op, int32_t *arg)
{
    return replay_test_take_ui_cmt_guard(op, arg, NULL);
}
#endif


/**
 * @brief Doplňková data checkpointu pro kazetu (st_REPLAY_CKPT::aux).
 *
 * Snapshot nese stav transportu a polohu, ne obsah pásky; nahrávání pásku mění
 * jen připojením bloků na konec (a uložením po nahrávání s příponou
 * pásky), takže návrat stačí zkrácením na značku. Značka existuje vždy:
 * popisuje i stav "bez pásky" (present false) - návrat na takový
 * checkpoint pásku vložené nahráváním do nové pásky vysune.
 *
 * Vlastnictví: mark a rec patří struktuře (replay_ckpt_tape_free()).
 *
 * @invariant present == false => has_mark == false.
 */
typedef struct st_REPLAY_CKPT_TAPE
{
    bool present;               /**< true = páska byla vložená */
    bool has_mark;              /**< true = mark platí (vložená páska a značku šlo pořídit) */
    st_CMTTMZ_TAPE_MARK mark;   /**< značka pásky (bloky, poslední blok, hlavička, Modified, cesta) */
    st_CMT_RECORD_CKPT *rec;    /**< kopie nahrávání (checkpoint během RECORD), jinak NULL */
    uint8_t *unet;              /**< stav vrstvy sítě karty Unicard (unicard_net_host_state_save()), NULL = bez něj */
    size_t unet_len;            /**< délka `unet` */
    int unet_link;              /**< linka sítě karty, jak ji vidí modul */
    uint64_t unet_bytes;        /**< záznam: dosud zapsaná data sítě (strop REPLAY_UNICARD_NET_LIMIT) */
} st_REPLAY_CKPT_TAPE;


/** @brief Uvolní st_REPLAY_CKPT_TAPE (aux_free checkpointu). @param p Data. */
static void replay_ckpt_tape_free(void *p)
{
    st_REPLAY_CKPT_TAPE *t = (st_REPLAY_CKPT_TAPE *)p;
    if (!t) return;
    cmttmz_tape_mark_free(&t->mark);
    cmt_record_ckpt_free(t->rec);
    g_free(t->unet);
    g_free(t);
}


/** @brief Číslo aktuálního bloku vložené pásky, -1 = žádná páska nebo blok. */
static int replay_tape_block(void)
{
    if (!CMT_TEST_FILLED || !g_cmt.ext->block) return -1;
    return cmtext_block_get_block_id(g_cmt.ext->block);
}


/**
 * @brief Uloží checkpoint aktuálního stavu (bod B_f nebo start v pauze).
 *
 * Vynechá ho, když jsou checkpointy vypnuté, běží autotype (jeho průběh
 * snapshot nenese) nebo se nahrává na kazetu s bufferem hran nad
 * REPLAY_CKPT_RECORD_MAX_BYTES (menší buffer si checkpoint zkopíruje).
 * Checkpoint si pamatuje značku vložené pásky (počet bloků, Modified),
 * návrat na něj pásku zkrátí. Vynechá ho i při přehrávání bez odchýlení, když checkpoint
 * téhož snímku už existuje (po seeku zpět): přehrávání je deterministické,
 * nový by byl shodný a jeho uložení by smazalo novější checkpointy (N82).
 * Snapshot je i s RAMdiskem jako start záznamu; za běhu emulace se ukládá
 * v snapshot safe-pointu (emu vlákno mezi instrukcemi).
 */
static void replay_ckpt_take_ex(bool keep_newer);
static bool replay_ckpt_capture(st_REPLAY_CKPT *c, unsigned flags);
static void replay_ckpt_fill_state(st_REPLAY_CKPT *c, st_CMT_RECORD_CKPT *rec);

static void replay_ckpt_take(void)
{
    replay_ckpt_take_ex(false);
}


/**
 * @brief Uloží checkpoint; @p keep_newer = vložit podle snímku a novější
 *        ponechat (replay_ckpt_ring_insert(), goto při přehrávání).
 *
 * Podmínky vynechání jako replay_ckpt_take().
 */
static void replay_ckpt_take_ex(bool keep_newer)
{
    if (!s_ckpt.capacity || !s_ckpt_interval) return;
    if (s_play && !s_deviated && replay_ckpt_ring_has_frame(&s_ckpt, replay_current_frame())) return;
    st_REPLAY_CKPT c;
    if (!replay_ckpt_capture(&c, REPLAY_CKPT_F_AT_FRAME)) return;
    if (keep_newer) replay_ckpt_ring_insert(&s_ckpt, &c);
    else replay_ckpt_ring_push(&s_ckpt, &c);
}


#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
/** @brief Uvolní kopii stínového zásobníku checkpointu (st_REPLAY_CKPT::dbg_free). @param p st_CALLSTACK_STATE. */
static void replay_ckpt_callstack_free(void *p)
{
    callstack_state_free((st_CALLSTACK_STATE *)p);
}
#endif


/** @brief Uvolní surový obraz checkpointu (st_REPLAY_CKPT::snap_free). @param p st_SNAPSHOT_RAW. */
static void replay_ckpt_raw_free(void *p)
{
    snapshot_raw_free((st_SNAPSHOT_RAW *)p);
}


/**
 * @brief Pořídí checkpoint aktuálního stavu do @p c (zatím mimo buffer).
 *
 * Stav stroje jako surový obraz (snapshot_checkpoint_save(), i s RAM
 * diskem a framebufferem, bez obsahu pásky); stránky velkých položek
 * sdílí s nejbližším starším checkpointem bufferu. Doplní značku pásky
 * (aux), kopii stínového zásobníku volání (dbg, jen se zapnutým
 * callstackem), kurzory záznamu nebo přehrávání a čas poslední hranice
 * snímku.
 *
 * @param[out] c     Checkpoint (vlastnictví dat přechází na volajícího,
 *                   typicky replay_ckpt_ring_push() / _insert()).
 * @param flags      REPLAY_CKPT_F_AT_FRAME (bod B_f nebo start) nebo
 *                   REPLAY_CKPT_F_SHORT (kdekoli ve snímku);
 *                   REPLAY_CKPT_F_FRAMEBUFFER se doplní vždy.
 * @return false = vynechán (běží autotype, nahrávání na kazetu s velkým
 *         bufferem hran, chyba uložení; chyba se vypíše na stderr).
 * @pre Vlákno emulátoru v pauze nebo v snapshot safe-pointu (nastaví se
 *      na dobu uložení).
 */
static bool replay_ckpt_capture(st_REPLAY_CKPT *c, unsigned flags)
{
    memset(c, 0, sizeof(*c));
    if (g_pio8255.vkbd_autotype) return false;

    /* nahrávání: kopie bufferu hran jen do meze, jinak checkpoint vynechat */
    st_CMT_RECORD_CKPT *rec = NULL;
    if (CMT_TEST_RECORD)
    {
        rec = cmt_record_ckpt_take(s_ckpt_record_max, NULL);
        if (!rec) return false;
    };

    /* základ pro sdílení stránek: nejbližší starší (nebo stejný) checkpoint */
    const st_SNAPSHOT_RAW *base = NULL;
    guint bi = 0;
    if (replay_ckpt_ring_find_step(&s_ckpt, g_mzarch_main.step_count, g_media_writes, NULL, NULL, &bi)
        != REPLAY_CKPT_NONE)
    {
        base = (const st_SNAPSHOT_RAW *)replay_ckpt_ring_get(&s_ckpt, bi)->snap;
    };

    bool saved_ramdisk = g_snapshot_settings.include_ramdisk;
    bool saved_sp = g_emulator.snapshot_safepoint;
    g_snapshot_settings.include_ramdisk = true;
    g_emulator.snapshot_safepoint = true;
    st_SNAPSHOT_RAW *raw = NULL;
    snap_cmt_set_embed_tape(false);
    en_SNAPSHOT_RESULT sr = snapshot_checkpoint_save(SNAPSHOT_CKPT_F_NONE, base, s_ckpt.page_bytes, &raw);
    snap_cmt_set_embed_tape(true);
    g_emulator.snapshot_safepoint = saved_sp;
    g_snapshot_settings.include_ramdisk = saved_ramdisk;
    if (sr != SNAPSHOT_OK)
    {
        fprintf(stderr, "[REPLAY] checkpoint at frame %u failed: %s\n", replay_current_frame(),
                snapshot_result_to_string(sr));
        cmt_record_ckpt_free(rec);
        return false;
    };

    c->frame = replay_current_frame();
    c->ticks = gdg_get_total_ticks();
    c->step = g_mzarch_main.step_count;
    c->flags = flags | REPLAY_CKPT_F_FRAMEBUFFER;
    c->boundary_ticks = (flags & REPLAY_CKPT_F_AT_FRAME) ? c->ticks : s_boundary_ticks;
    c->snap = raw;
    c->snap_free = replay_ckpt_raw_free;
    c->snap_size = snapshot_raw_own_bytes(raw);
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* R7: stínový zásobník volání se vrací se stavem (jen zapnutý callstack) */
    c->dbg = callstack_state_save(&c->dbg_size);
    c->dbg_free = replay_ckpt_callstack_free;
#endif
    replay_ckpt_fill_state(c, rec);
    return true;
}


/**
 * @brief Doplní do checkpointu značku pásky a stav záznamu nebo přehrávání.
 * @param c   Checkpoint se stavem stroje.
 * @param rec Kopie nahrávání na kazetu (převezme ji aux), NULL = žádná.
 */
static void replay_ckpt_fill_state(st_REPLAY_CKPT *c, st_CMT_RECORD_CKPT *rec)
{
    c->media_writes = g_media_writes;
    c->tape_block = replay_tape_block();
    st_REPLAY_CKPT_TAPE *tape = g_new0(st_REPLAY_CKPT_TAPE, 1);
    tape->present = CMT_TEST_FILLED;
    tape->has_mark = tape->present && (EXIT_SUCCESS == cmttmz_tape_mark_get(&tape->mark));
    tape->rec = rec;
    /* Síť karty: stav vrstvy (čísla, spojení a dotazy modulu, při
     * přehrávání i fakty čekající na doručení) nese každý checkpoint,
     * záznamu, přehrávání i osy historie. */
    tape->unet = unicard_net_host_state_save(&tape->unet_link, &tape->unet_len);
    tape->unet_bytes = s_unet_bytes;
    c->aux = tape;
    c->aux_free = replay_ckpt_tape_free;
    /* data posledního bloku nese značka jen u bloku, který připojení přestaví;
     * příznaky neuloženo jeden bajt na blok */
    c->aux_size = sizeof(*tape) + cmt_record_ckpt_bytes(rec) + (tape->mark.last_data ? tape->mark.last_len : 0)
                 + (tape->mark.unsaved ? tape->mark.block_count : 0) + tape->unet_len;
    if (s_rec)
    {
        c->events_len = s_rec->events->len;
        c->hashes_len = s_rec->hashes->len;
        c->media_len = s_rec->media->len;
        c->cmthack_count = s_cmthack_count;
        memcpy(c->last_kbd, s_last_kbd, sizeof(c->last_kbd));
        memcpy(c->last_joy, s_last_joy, sizeof(c->last_joy));
    }
    else if (s_play)
    {
        c->ev_cursor = s_ev_cursor;
        c->hash_cursor = s_hash_cursor;
        c->cmthack_cursor = s_cmthack_cursor;
        c->record_count = s_record_count;
        memcpy(c->play_kbd, s_play_kbd, sizeof(c->play_kbd));
        memcpy(c->play_joy, s_play_joy, sizeof(c->play_joy));
        c->deviated = s_deviated;
    };
    if (s_hist_on)
    {
        /* osa historie: checkpoint se čte v poloze live i past; počet
         * událostí je kurzor událostí, poslední vstupy jsou aktuální vstupy */
        if (s_rec)
        {
            c->ev_cursor = c->events_len;
            c->hash_cursor = c->hashes_len;
            c->cmthack_cursor = (guint)c->cmthack_count;
            memcpy(c->play_kbd, c->last_kbd, sizeof(c->play_kbd));
            memcpy(c->play_joy, c->last_joy, sizeof(c->play_joy));
        }
        else
        {
            c->events_len = c->ev_cursor;
            c->hashes_len = c->hash_cursor;
            c->media_len = s_play->media->len;
            c->cmthack_count = (int)c->cmthack_cursor;
            memcpy(c->last_kbd, c->play_kbd, sizeof(c->last_kbd));
            memcpy(c->last_joy, c->play_joy, sizeof(c->last_joy));
        };
    };
}


/** @brief Bod B_f: checkpoint, je-li tento snímek na řadě. */
static void replay_ckpt_on_boundary(void)
{
    uint32_t f = replay_current_frame();
    if (s_ckpt_interval && f > 0 && (f % s_ckpt_interval) == 0) replay_ckpt_take();
}


/**
 * @brief Načte snapshot záznamu vstupů s páskou ze záznamu.
 *
 * Komponenta "cmt" po dobu načtení použije vloženou pásku (kopii ze
 * záznamu nebo pásku vloženou při startu záznamu) a soubor z cesty ve
 * snapshotu neotevírá (snap_cmt_set_keep_inserted_tape()). Komponenty
 * "fdc" a "qdisk" vracejí mechanikám pole média ze snapshotu jako dřív
 * (hash `periph` je zahrnuje) a zpráva o jiných médiích se neukazuje
 * (snapshot_media_set_replay_load()).
 *
 * @param data Snapshot (snapshot_save_to_buffer()). @param size Velikost.
 * @return Výsledek snapshot_load_from_buffer().
 * @pre Vlákno emulátoru, emulace v pauze.
 */
static en_SNAPSHOT_RESULT replay_snapshot_load(const uint8_t *data, size_t size)
{
    snap_cmt_set_keep_inserted_tape(true);
    snapshot_media_set_replay_load(true);
    en_SNAPSHOT_RESULT sr = snapshot_load_from_buffer_ex(
        data, size, s_ckpt_load_quiet_screen ? SNAPSHOT_LOAD_F_NO_SCREEN_REFRESH : SNAPSHOT_LOAD_F_NONE);
    snapshot_media_set_replay_load(false);
    snap_cmt_set_keep_inserted_tape(false);
    return sr;
}


/**
 * @brief Načte stav stroje z checkpointu (paused smyčka).
 *
 * Páska se nejdřív vrátí na značku checkpointu (zkrácení o bloky připojené
 * nahráváním, poslední blok bajtově, Modified, cesta); checkpoint bez pásky
 * pásku vysune (cmt_eject_for_checkpoint(): bez zprávy, bez dialogu, bez
 * zápisu souboru a bez započtení zápisu na médium). Pak se otevře blok
 * (jako replay_media_prepare()). Checkpoint pořízený během nahrávání
 * vrátí i buffer hran (snap_cmt_set_record_restore()); probíhající
 * nahrávání load snapshotu zahodí bez zprávy (cmt_record_drop()).
 * Snapshot nenese průběh autotype ani matici VKBD, ty se vynulují
 * (checkpoint vzniká jen bez běžícího autotype).
 *
 * Stav stroje se načte ze surového obrazu (snapshot_checkpoint_load())
 * se stejným zacházením s páskou a médii jako replay_snapshot_load().
 *
 * @return NULL = načteno, jinak chyba anglicky (stav stroje pak nemusí
 *         odpovídat žádnému snímku).
 * @post `s_frame` = snímek checkpointu, `s_boundary_ticks` = čas jeho
 *       posledního bodu B_f; u checkpointu REPLAY_CKPT_F_AT_FRAME emulace
 *       stojí na hranici snímku, u krátkého uprostřed snímku.
 */
static const char *replay_ckpt_load(const st_REPLAY_CKPT *c, char *errbuf, size_t errsize)
{
    const st_REPLAY_CKPT_TAPE *tape = (const st_REPLAY_CKPT_TAPE *)c->aux;
    if (tape && !tape->present)
    {
        /* checkpoint bez pásky: páska vložená nahráváním nebo novou páskou pryč */
        if (CMT_TEST_FILLED)
        {
            device_state_lock();
            cmt_eject_for_checkpoint();
            device_state_unlock();
        };
    }
    else if (tape && (!tape->has_mark || !CMT_TEST_FILLED || cmt_tape_mark_restore(&tape->mark) != EXIT_SUCCESS))
    {
        return "cannot return the tape to the checkpoint";
    };

    if (c->tape_block >= 0 && CMT_TEST_FILLED && replay_tape_block() != c->tape_block)
    {
        st_CMTEXT_CONTAINER *ct = cmtext_get_container(g_cmt.ext);
        if (!ct || !ct->cb_open_block || ct->cb_open_block(c->tape_block) != EXIT_SUCCESS)
        {
            return "cannot reopen the tape block of the checkpoint";
        };
    };
    /* Osa historie: živý stav sítě karty počká, než se stroj vrátí do bodu
     * odložení (stav minulosti přehrává vrstva z osy). */
    if (s_hist_on) replay_hist_net_park();
    snap_cmt_set_record_restore(tape ? tape->rec : NULL);
    snap_cmt_set_keep_inserted_tape(true);
    snapshot_media_set_replay_load(true);
    en_SNAPSHOT_RESULT sr = snapshot_checkpoint_load(
        (const st_SNAPSHOT_RAW *)c->snap,
        s_ckpt_load_quiet_screen ? SNAPSHOT_LOAD_F_NO_SCREEN_REFRESH : SNAPSHOT_LOAD_F_NONE);
    snapshot_media_set_replay_load(false);
    snap_cmt_set_keep_inserted_tape(false);
    snap_cmt_set_record_restore(NULL);
    if (sr != SNAPSHOT_OK)
    {
        g_snprintf(errbuf, errsize, "checkpoint load failed: %s", snapshot_result_to_string(sr));
        return errbuf;
    };
    pio8255_set_autotype(NULL);
    memset(g_pio8255.vkbd_matrix, 0xFF, sizeof(g_pio8255.vkbd_matrix));
    if (tape && tape->unet)
    {
        /* Síť karty: přehrávání a osa historie přesně (a hned doručit fakty
         * snímku, které checkpoint z bodu B_f zastihl před doručením),
         * záznam jako výpadek (sokety hostitele patří zahozené budoucnosti). */
        if (unicard_net_host_state_restore(tape->unet_link, tape->unet, tape->unet_len) != 0)
        {
            fprintf(stderr, "[REPLAY] checkpoint at frame %u: invalid Unicard network state\n", c->frame);
        };
        if (s_rec || s_hist_on) s_unet_bytes = tape->unet_bytes;
        unicard_net_host_play_flush();
    };
    s_net_park_calls = false;
    s_frame = c->frame;
    /* krátký checkpoint leží uprostřed snímku: hranice zůstává bodem B_f */
    s_boundary_ticks = c->boundary_ticks;
    return NULL;
}


/** @brief Text odmítnutí podle výsledku hledání checkpointu. */
static const char *replay_ckpt_refusal(en_REPLAY_CKPT_FIND r, guint idx, uint32_t max_frame, char *errbuf,
                                       size_t errsize)
{
    if (r == REPLAY_CKPT_MEDIA_WRITTEN)
    {
        g_snprintf(errbuf, errsize, "a disk or the tape was written or ejected after frame %u; "
                   "rewinding past a media change is not possible",
                   replay_ckpt_ring_get(&s_ckpt, idx)->frame);
        return errbuf;
    };
    if (!s_ckpt_interval) return "checkpoints are off";
    if (!s_ckpt.count)
    {
        g_snprintf(errbuf, errsize, "no checkpoint at or before frame %u", max_frame);
        return errbuf;
    };
    g_snprintf(errbuf, errsize, "no checkpoint at or before frame %u (the oldest kept is frame %u)", max_frame,
               replay_ckpt_ring_get(&s_ckpt, 0)->frame);
    return errbuf;
}


/* ================================================================
 * Záznam (emu vlákno)
 * ================================================================ */

/**
 * @brief Strop dat sítě karty pro nový záznam nebo osu historie (s_unet_bytes 0).
 *
 * REPLAY_UNICARD_NET_LIMIT, pro testy z proměnné prostředí
 * `MZ800EMU_REPLAY_UNICARD_NET_LIMIT` (jen s volbou MZ_TEST_HOOKS, define
 * MZ800EMU_TEST_HOOKS; distribuce má vždy REPLAY_UNICARD_NET_LIMIT).
 */
static void replay_unet_limit_reset(void)
{
    s_unet_bytes = 0;
    s_unet_limit = REPLAY_UNICARD_NET_LIMIT;
#ifdef MZ800EMU_TEST_HOOKS
    const char *lim = g_getenv("MZ800EMU_REPLAY_UNICARD_NET_LIMIT");
    if (lim && lim[0]) s_unet_limit = g_ascii_strtoull(lim, NULL, 10);
#endif
}


/**
 * @brief Přehrávání: virtuální server DHCP karty Unicard dostane nastavení ze záznamu.
 *
 * Záznam bez klíče `unicard_net_dhcp` (starší) dostane výchozí hodnoty:
 * starší záznamy s modulem 0.37 před připojením k vrstvě hostitele vznikly
 * bez linky (DHCP nikdy neběželo), takže na hodnotách nezáleží.
 * @param d Přehrávaný záznam.
 */
static void replay_play_set_unet_dhcp(const st_REPLAY_DATA *d)
{
    st_UNICARD_NET_DHCP dh;
    if (d->unicard_net_dhcp_known)
    {
        dh.ip = d->unicard_net_dhcp[REPLAY_UNICARD_NET_DHCP_IP];
        dh.netmask = d->unicard_net_dhcp[REPLAY_UNICARD_NET_DHCP_NETMASK];
        dh.gateway = d->unicard_net_dhcp[REPLAY_UNICARD_NET_DHCP_GATEWAY];
        dh.dns = d->unicard_net_dhcp[REPLAY_UNICARD_NET_DHCP_DNS];
        dh.dns2 = d->unicard_net_dhcp[REPLAY_UNICARD_NET_DHCP_DNS2];
    }
    else
    {
        unicard_get_net_dhcp_defaults(&dh);
    };
    unicard_set_net_dhcp_override(&dh);
}


/** @brief Připojí událost do záznamu s aktuálním snímkem. */
static void replay_rec_log(st_REPLAY_EVENT *ev, en_REPLAY_EV_AT at)
{
    ev->frame = replay_current_frame();
    ev->at = at;
    replay_data_add_event(s_rec, ev);
}


bool replay_unicard_net_log(int kind, uint32_t id, uint32_t value, const uint8_t *data, uint32_t len)
{
    if (!s_rec) return true;
    if (len && (s_unet_bytes + len) > s_unet_limit)
    {
        if (s_hist_on)
        {
            /* osa historie: síť běží dál, osu ukončí řez (paměť osy má strop) */
            replay_hist_note_cut("unicard_net");
            return true;
        };
        char w[160];
        g_snprintf(w, sizeof(w), "the Unicard network data exceeded %" G_GUINT64_FORMAT
                   " bytes; the recording continued with a network outage", s_unet_limit);
        replay_data_add_warning(s_rec, w);
        fprintf(stderr, "[REPLAY] %s (frame %u)\n", w, replay_current_frame());
        return false;
    };
    s_unet_bytes += len;
    st_REPLAY_EVENT ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = REPLAY_EV_UNICARD_NET;
    ev.net_fact = (uint32_t)kind;
    ev.net_id = id;
    ev.net_value = value;
    ev.data = (uint8_t *)data;
    ev.data_len = data ? len : 0;
    replay_rec_log(&ev, REPLAY_AT_BOUNDARY);
    return true;
}


/**
 * @brief Vzorek vstupů: změněnou matici a stavy joysticků zapíše jako události.
 * @param at    Poloha událostí.
 * @param force true = zapsat i beze změny (start záznamu).
 */
static void replay_rec_sample(en_REPLAY_EV_AT at, bool force)
{
    st_REPLAY_EVENT ev;
    uint8_t m[REPLAY_KBD_COLS];
    replay_effective_kbd(m);
    if (force || memcmp(m, s_last_kbd, sizeof(m)) != 0)
    {
        memset(&ev, 0, sizeof(ev));
        ev.kind = REPLAY_EV_KBD;
        memcpy(ev.kbd, m, sizeof(m));
        replay_rec_log(&ev, at);
        memcpy(s_last_kbd, m, sizeof(m));
    };
#ifdef HAVE_JOY
    for (int d = 0; d < REPLAY_JOY_PORTS && d < JOY_DEVID_COUNT; d++)
    {
        /* Zapisuje se stav, který program vidí: i stisk z MCP (mcp_press),
         * který joy_read_byte() přičte k libovolnému typu portu. */
        uint8_t s = (uint8_t)(g_joy.dev[d].state & (uint8_t)~g_joy.dev[d].mcp_press);
        if (force || s != s_last_joy[d])
        {
            memset(&ev, 0, sizeof(ev));
            ev.kind = REPLAY_EV_JOY;
            ev.joy_port = (uint8_t)d;
            ev.joy_state = s;
            replay_rec_log(&ev, at);
            s_last_joy[d] = s;
        };
    };
#endif
}


/** @brief Hash do záznamu; řádek téhož snímku nahradí. */
static void replay_rec_hash(void)
{
    st_REPLAY_HASH_ROW row;
    replay_compute_hash(&row, replay_current_frame());
    GArray *h = s_rec->hashes;
    if (h->len && g_array_index(h, st_REPLAY_HASH_ROW, h->len - 1).frame == row.frame)
    {
        g_array_index(h, st_REPLAY_HASH_ROW, h->len - 1) = row;
    }
    else
    {
        replay_data_add_hash(s_rec, &row);
    };
}


/** @brief Provede reset a zapíše ho do záznamu. */
static void replay_rec_reset(en_REPLAY_EV_AT at)
{
    s_internal_reset = true;
    mzarch_main_reset_now();
    s_internal_reset = false;
    st_REPLAY_EVENT ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = REPLAY_EV_RESET;
    replay_rec_log(&ev, at);
}


/** @brief Spustí autotype a zapíše ho do záznamu (text převezme). */
static void replay_rec_autotype(char *text, uint32_t kd_ms, uint32_t ku_ms, en_REPLAY_EV_AT at)
{
    replay_apply_autotype(text, kd_ms, ku_ms);
    st_REPLAY_EVENT ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = REPLAY_EV_AUTOTYPE;
    ev.text = text ? text : (char *)"";
    ev.kd_ms = kd_ms;
    ev.ku_ms = ku_ms;
    replay_rec_log(&ev, at);
    g_free(text);
}


/** @brief Provede operaci kazety a při záznamu ji zapíše jako událost `cmt`. */
static void replay_cmt_run(en_REPLAY_CMT_OP op, int32_t arg, const char *path, en_REPLAY_EV_AT at)
{
    (void)replay_media_cmt_execute(op, arg, path);
    /* Revize stavu (state_rev.h, Z9): operace kazety z UI nebo záznamu. */
    STATE_REV_BUMP(STATE_REV_SRC_TAPE);
    if (!s_rec) return;
    st_REPLAY_EVENT ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = REPLAY_EV_CMT;
    ev.cmd = (char *)replay_cmt_op_name(op);
    ev.arg = arg;
    ev.text = (char *)path;
    replay_rec_log(&ev, at);
}


/**
 * @brief Nastaví nebo shodí bit REPLAY_HOOK_UI podle čekajících vstupů z UI.
 *
 * Bit drží, dokud čeká operace kazety, autotype, nové prodlevy autotype,
 * změna okna VKBD nebo sken klávesnice hostitele mimo záznam; hlavní
 * smyčka pak volá replay_on_frame_boundary() i bez záznamu.
 *
 * @pre Volající drží s_lock.
 */
static void replay_ui_hook_refresh_locked(void)
{
    bool any = !g_queue_is_empty(&s_ui_cmt) || s_pending_autotype || s_pending_delays || s_off_host_pending;
    for (int i = 0; i < REPLAY_KBD_COLS && !any; i++)
    {
        any = (s_off_vkbd_press[i] | s_off_vkbd_release[i]) != 0;
    };
    if (any) g_atomic_int_or((guint *)&g_replay_frame_hook, REPLAY_HOOK_UI);
    else g_atomic_int_and((guint *)&g_replay_frame_hook, ~(guint)REPLAY_HOOK_UI);
}


/** @brief Zahodí čekající prodlevy autotype, změny VKBD a sken klávesnice hostitele mimo záznam. @pre Drží s_lock. */
static void replay_ui_off_clear_locked(void)
{
    s_pending_delays = false;
    s_off_host_pending = false;
    memset(s_off_vkbd_press, 0, sizeof(s_off_vkbd_press));
    memset(s_off_vkbd_release, 0, sizeof(s_off_vkbd_release));
}


/**
 * @brief Převede klávesy okna VKBD do cesty záznamu (`s_ui_vkbd`).
 *
 * Volá se na začátku záznamu a osy historie. Přesune jen klávesy, které drží
 * okno VKBD (`s_win_vkbd`); klávesy držené z MCP (`input_press_key`, HID
 * skript) a při startu z kazety zůstanou ve `vkbd_matrix`, protože jejich
 * uvolnění mění jen ji. Výsledná matice se nezmění: přesunuté klávesy se
 * hned promítnou do `keyboard_matrix`, jako by je převzal bod B_f.
 *
 * @pre Emu vlákno, drží s_lock; `s_host_kbd` už má matici hostitele.
 */
static void replay_vkbd_take_locked(void)
{
    for (int i = 0; i < REPLAY_KBD_COLS; i++)
    {
        /* klávesu okna mohlo mezitím pustit "uvolnit vše" z MCP */
        uint8_t win = s_win_vkbd[i] | g_pio8255.vkbd_matrix[i];
        s_ui_vkbd[i] = win;
        g_pio8255.vkbd_matrix[i] |= (uint8_t)~win;
        g_pio8255.keyboard_matrix[i] &= win;
    };
    memset(s_win_vkbd, 0xFF, sizeof(s_win_vkbd));
    memcpy(s_fed_kbd, g_pio8255.keyboard_matrix, sizeof(s_fed_kbd));
}


/**
 * @brief Vrátí klávesy okna VKBD z cesty záznamu do `vkbd_matrix`.
 *
 * Opak replay_vkbd_take_locked() na konci záznamu a osy historie. Klávesy
 * držené z MCP ve `vkbd_matrix` zůstanou. `keyboard_matrix` dostane zpět
 * jen matici hostitele, jinak by v ní klávesa okna (nebo klávesa
 * z přehrané minulosti) zůstala stisknutá do dalšího skenu; matici, kterou
 * mezitím zapsal někdo jiný (načtený snapshot), nemění.
 *
 * @pre Emu vlákno, drží s_lock.
 */
static void replay_vkbd_give_locked(void)
{
    if (memcmp(g_pio8255.keyboard_matrix, s_fed_kbd, sizeof(s_fed_kbd)) == 0)
    {
        memcpy(g_pio8255.keyboard_matrix, s_host_kbd, sizeof(s_host_kbd));
    };
    for (int i = 0; i < REPLAY_KBD_COLS; i++) g_pio8255.vkbd_matrix[i] &= s_ui_vkbd[i];
    memcpy(s_win_vkbd, s_ui_vkbd, sizeof(s_win_vkbd));
    memset(s_ui_vkbd, 0xFF, sizeof(s_ui_vkbd));
}


/**
 * @brief Provede (nebo zahodí) vstupy z UI čekající mimo záznam.
 *
 * Autotype, nové prodlevy autotype, změny okna VKBD a sken klávesnice
 * hostitele, které UI zařadilo mimo záznam (replay_host_autotype(),
 * replay_host_autotype_delays(), replay_host_vkbd_set(),
 * replay_host_keyboard_submit()). Emu vlákno je tak mění samo: UI vlákno
 * dřív zapisovalo ukazatel autotype, matici VKBD a matici klávesnice
 * souběžně s jejich čtením. Revizi stavu zvedne jen skutečná změna (sken
 * klávesnice se stejnou maticí a stejným joystickem nic nemění).
 *
 * @param apply true = provést; false = zahodit (přehrávání).
 * @pre Emu vlákno, neběží záznam.
 */
static void replay_ui_off_drain(bool apply)
{
    uint8_t press[REPLAY_KBD_COLS], release[REPLAY_KBD_COLS];
    uint8_t host[REPLAY_KBD_COLS];
    g_mutex_lock(&s_lock);
    bool do_host = s_off_host_pending;
    memcpy(host, s_off_host_kbd, sizeof(host));
    int host_joy_dev = s_off_host_joy_dev;
    uint8_t host_joy_state = s_off_host_joy_state;
    bool do_at = s_pending_autotype;
    char *at_text = s_pending_autotype_text;
    uint32_t kd = s_pending_kd_ms, ku = s_pending_ku_ms;
    s_pending_autotype = false;
    s_pending_autotype_text = NULL;
    bool do_delays = s_pending_delays;
    uint32_t dkd = s_pending_delay_kd_ms, dku = s_pending_delay_ku_ms;
    memcpy(press, s_off_vkbd_press, sizeof(press));
    memcpy(release, s_off_vkbd_release, sizeof(release));
    replay_ui_off_clear_locked();
    replay_ui_hook_refresh_locked();
    g_mutex_unlock(&s_lock);

    if (apply)
    {
        /* Revize stavu (state_rev.h, Z9): vstupy z UI mimo záznam, jen při
         * skutečné změně (autotype, prodlevy, VKBD, klávesnice hostitele). */
        bool changed = do_at || do_delays;
        for (int i = 0; i < REPLAY_KBD_COLS && !changed; i++) changed = (press[i] | release[i]) != 0;
        if (do_host)
        {
            if (memcmp(g_pio8255.keyboard_matrix, host, sizeof(host)) != 0)
            {
                memcpy(g_pio8255.keyboard_matrix, host, sizeof(host));
                changed = true;
            };
#ifdef HAVE_JOY
            if (host_joy_dev >= 0 && host_joy_dev < JOY_DEVID_COUNT && g_joy.dev[host_joy_dev].state != host_joy_state)
            {
                g_joy.dev[host_joy_dev].state = host_joy_state;
                changed = true;
            };
#else
            (void)host_joy_dev;
            (void)host_joy_state;
#endif
        };
        if (changed) STATE_REV_BUMP(STATE_REV_SRC_INPUT);
        if (do_at) replay_apply_autotype(at_text, kd, ku);
        if (do_delays)
        {
            pio8255_autotype_set_key_down_ms((double)dkd);
            pio8255_autotype_set_key_up_ms((double)dku);
        };
        for (int i = 0; i < REPLAY_KBD_COLS; i++)
        {
            g_pio8255.vkbd_matrix[i] = (uint8_t)((g_pio8255.vkbd_matrix[i] & ~press[i]) | release[i]);
            s_win_vkbd[i] = (uint8_t)((s_win_vkbd[i] & ~press[i]) | release[i]);
        };
    };
    g_free(at_text);
}


/**
 * @brief Vyřídí operace kazety z UI.
 *
 * Mimo záznam je hned provede (tak jako dřív UI vlákno), při záznamu je
 * zapíše s polohou @p at, při přehrávání je zahodí. Operaci s podmínkami
 * (replay_host_cmt_guarded()), které už neplatí, zahodí i mimo přehrávání:
 * neprovede ji ani nezapíše a zvedne čítač cmt_request_note_window_drop()
 * (okno ukáže varování; operace zahozené při přehrávání se nepočítají).
 *
 * @param at Poloha (B_f = `b`, pauza na hranici = `p`).
 */
static void replay_ui_cmt_drain(en_REPLAY_EV_AT at)
{
    while (1)
    {
        g_mutex_lock(&s_lock);
        st_REPLAY_UI_CMT *u = (st_REPLAY_UI_CMT *)g_queue_pop_head(&s_ui_cmt);
        replay_ui_hook_refresh_locked();
        g_mutex_unlock(&s_lock);
        if (!u) break;
        if (!s_play && !replay_media_cmt_guard_holds(&u->guard, u->arg))
        {
            printf("Virtual CMT: '%s' dropped, the deck changed since the request.\n", replay_cmt_op_name(u->op));
            /* okno ohlásí jedno varování (při přehrávání se zahazuje vše a nehlásí) */
            cmt_request_note_window_drop();
        }
        else if (!s_play) replay_cmt_run(u->op, u->arg, u->path, at);
        g_free(u->path);
        g_free(u);
    };
}


/** @brief true = z UI čeká operace kazety, nebo vstup mimo záznam (bit REPLAY_HOOK_UI). */
static bool replay_ui_cmt_pending(void)
{
    return (g_atomic_int_get(&g_replay_frame_hook) & REPLAY_HOOK_UI) != 0;
}


/** @brief Bod B_f při záznamu (kroky 1-5 z tabulky v hlavičce). */
static void replay_rec_boundary(void)
{
    g_mutex_lock(&s_lock);
    /* Sken klávesnice hostitele zařazený mimo záznam těsně kolem startu
     * záznamu (UI četlo režim před startem): je novější než s_host_kbd,
     * převezme se tady, jinak by čekal do konce záznamu a pak se zapsal
     * zastaralý. */
    if (s_off_host_pending)
    {
        memcpy(s_host_kbd, s_off_host_kbd, sizeof(s_host_kbd));
        s_host_joy_dev = s_off_host_joy_dev;
        s_host_joy_state = s_off_host_joy_state;
        s_off_host_pending = false;
        replay_ui_hook_refresh_locked();
    };
    bool do_reset = s_pending_reset;
    s_pending_reset = false;
    uint8_t host[REPLAY_KBD_COLS];
    for (int i = 0; i < REPLAY_KBD_COLS; i++) host[i] = s_host_kbd[i] & s_ui_vkbd[i];
    int joy_dev = s_host_joy_dev;
    uint8_t joy_state = s_host_joy_state;
    bool do_at = s_pending_autotype;
    char *at_text = s_pending_autotype_text;
    uint32_t kd = s_pending_kd_ms, ku = s_pending_ku_ms;
    s_pending_autotype = false;
    s_pending_autotype_text = NULL;
    g_mutex_unlock(&s_lock);

    if (do_reset) replay_rec_reset(REPLAY_AT_BOUNDARY);

    memcpy(g_pio8255.keyboard_matrix, host, sizeof(host));
    memcpy(s_fed_kbd, host, sizeof(s_fed_kbd));
#ifdef HAVE_JOY
    if (joy_dev >= 0 && joy_dev < JOY_DEVID_COUNT) g_joy.dev[joy_dev].state = joy_state;
#else
    (void)joy_dev;
    (void)joy_state;
#endif
    replay_rec_sample_host_joystick();

    if (do_at) replay_rec_autotype(at_text, kd, ku, REPLAY_AT_BOUNDARY);
    if (replay_ui_cmt_pending()) replay_ui_cmt_drain(REPLAY_AT_BOUNDARY);

    replay_rec_sample(REPLAY_AT_BOUNDARY, false);

    if (!s_hist_on && (replay_current_frame() % s_rec->hash_interval) == 0) replay_rec_hash();
}


/** @brief V pauze na hranici: čekající reset a autotype jako události `p`. */
static void replay_rec_paused(void)
{
    if (!replay_paused_at_boundary()) return;
    g_mutex_lock(&s_lock);
    bool do_reset = s_pending_reset;
    s_pending_reset = false;
    bool do_at = s_pending_autotype;
    char *at_text = s_pending_autotype_text;
    uint32_t kd = s_pending_kd_ms, ku = s_pending_ku_ms;
    s_pending_autotype = false;
    s_pending_autotype_text = NULL;
    g_mutex_unlock(&s_lock);
    if (do_reset)
    {
        replay_rec_reset(REPLAY_AT_PAUSE);
        replay_rec_sample(REPLAY_AT_PAUSE, false);
    };
    if (do_at)
    {
        /* Revize stavu (state_rev.h, Z8): autotype při záznamu v pauze. */
        STATE_REV_BUMP(STATE_REV_SRC_INPUT);
        replay_rec_autotype(at_text, kd, ku, REPLAY_AT_PAUSE);
    };
    if (replay_ui_cmt_pending()) replay_ui_cmt_drain(REPLAY_AT_PAUSE);
}


/** @brief Text k disku, jehož obraz v záznamu není (replay_media_needs_image_copy()). */
static const char s_image_copy_note[] = N_("The image of %s is too large to be stored in the input recording. Playback needs it "
                                           "exactly as it is now: copy the file before the program writes to it.");


/**
 * @brief Start záznamu (paused smyčka).
 * @param r       Požadavek.
 * @param errbuf  Buffer pro text chyby nebo poznámky. @param errsize Velikost bufferu.
 * @return NULL = v pořádku, jinak chyba anglicky.
 * @post Při úspěchu je v @p errbuf poznámka pro volajícího ("" = žádná), kterou uživatel
 *       dostal i jako zprávu.
 */
static const char *replay_rec_start(const st_REPLAY_REQ *r, char *errbuf, size_t errsize)
{
    if (!r->path || !r->path[0]) return "no file name";
    if (g_pio8255.vkbd_autotype) return "autotype is running; wait until it ends";
    if (CMT_TEST_RECORD) return "the tape is recording; stop the tape recording first";
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    if (freeze_count() > 0) return "Freeze Bytes are active; remove them first";
#endif

    /* Obraz ROM disku, páska s neuloženými změnami nebo zapisovatelný disk
     * karty GIDE nad limitem médií, jeden soubor v obou discích karty:
     * odmítnout dřív, než se startovní snapshot uloží a znovu načte
     * (odmítnutý start nic nemění). */
    const char *fit = replay_media_check_fits(errbuf, errsize);
    if (fit) return fit;

    /* Kompletní snapshot vždy s RAMdiskem (rozhodnutí 7), pak okamžité
     * načtení: záznam i přehrání vychází ze stejného načteného stavu. */
    bool saved_ramdisk = g_snapshot_settings.include_ramdisk;
    g_snapshot_settings.include_ramdisk = true;
    uint8_t *snap = NULL;
    size_t snap_size = 0;
    snap_cmt_set_embed_tape(false);
    en_SNAPSHOT_RESULT sr = snapshot_save_to_buffer("replay start", &snap, &snap_size);
    snap_cmt_set_embed_tape(true);
    g_snapshot_settings.include_ramdisk = saved_ramdisk;
    if (sr != SNAPSHOT_OK)
    {
        g_snprintf(errbuf, errsize, "start snapshot failed: %s", snapshot_result_to_string(sr));
        return errbuf;
    };
#if MZARCH == 800
    rrd_snapshot_keep_binding(true);
#endif
    sr = replay_snapshot_load(snap, snap_size);
#if MZARCH == 800
    rrd_snapshot_keep_binding(false);
#endif
    if (sr != SNAPSHOT_OK)
    {
        g_free(snap);
        g_snprintf(errbuf, errsize, "start snapshot reload failed: %s", snapshot_result_to_string(sr));
        return errbuf;
    };

    s_rec = replay_data_new();
    s_rec->emulator_version = g_strdup(EMULATOR_VERSION);
    s_rec->platform = g_strdup(MZARCH_NAME);
    s_rec->screen_ticks = VIDEO_SCREEN_TICKS;
    GDateTime *now = g_date_time_new_now_local();
    s_rec->created = g_date_time_format_iso8601(now);
    s_rec->rtc_base = g_date_time_format(now, "%Y-%m-%dT%H:%M:%S");
    s_rec->rtc_utc_offset = (int32_t)(g_date_time_get_utc_offset(now) / G_TIME_SPAN_SECOND);
    g_date_time_unref(now);
    replay_rtc_set_base(s_rec->rtc_base, s_rec->rtc_utc_offset);
    if (UNICARD_TEST_IS_CONNECTED)
    {
        replay_data_add_warning(s_rec, "the Unicard SD card is a host directory and is not part of the replay; "
                                       "play it back with the same SD card contents");
    };
    s_rec->description = g_strdup(r->description);
    s_rec->hash_interval = r->hash_interval ? r->hash_interval : REPLAY_DEFAULT_HASH_INTERVAL;
    s_rec->start_snapshot = snap;
    s_rec->start_snapshot_size = snap_size;
    if (devbus_is_initialized())
    {
        char idle[16];
        replay_devbus_idle_text(idle, sizeof(idle));
        s_rec->devbus_conflict = g_strdup(devbus_conflict_name(devbus_conflict_policy()));
        s_rec->devbus_bus_idle = g_strdup(idle);
    };
    const char *merr = replay_media_capture(s_rec, errbuf, errsize);
    if (merr)
    {
        /* záznam nezačne: startovní snapshot (týž stav) zůstane načtený */
        replay_data_free(s_rec);
        s_rec = NULL;
        replay_rtc_set_base(NULL, 0);
        return merr;
    };
    s_cmthack_count = 0;
    /* Síť karty: linka modulu a stav vrstvy (čísla spojení a dotazů) při
     * startu; fakty doručené za záznamu přibudou jako události unicard_net. */
    s_rec->unicard_net_state = unicard_net_host_state_save(&s_rec->unicard_net_cable, &s_rec->unicard_net_state_size);
    replay_unet_limit_reset();
    {
        /* virtuální server DHCP karty: za záznamu INI nejde změnit (settings_set
         * je za záznamu odmítnutý), stačí hodnoty při startu */
        st_UNICARD_NET_DHCP dh;
        unicard_get_net_dhcp_ini(&dh);
        s_rec->unicard_net_dhcp[REPLAY_UNICARD_NET_DHCP_IP] = dh.ip;
        s_rec->unicard_net_dhcp[REPLAY_UNICARD_NET_DHCP_NETMASK] = dh.netmask;
        s_rec->unicard_net_dhcp[REPLAY_UNICARD_NET_DHCP_GATEWAY] = dh.gateway;
        s_rec->unicard_net_dhcp[REPLAY_UNICARD_NET_DHCP_DNS] = dh.dns;
        s_rec->unicard_net_dhcp[REPLAY_UNICARD_NET_DHCP_DNS2] = dh.dns2;
        s_rec->unicard_net_dhcp_known = true;
    };

#ifdef HAVE_JOY
    for (int d = 0; d < JOY_DEVID_COUNT && d < REPLAY_JOY_PORTS; d++) s_rec->joy_type[d] = (int)g_joy.dev[d].type;
#endif

    s_start_screens = (uint64_t)g_gdg.total_elapsed.screens;
    s_frame = 0;
    s_boundary_ticks = gdg_get_total_ticks();
    s_start_ticks = s_boundary_ticks;
    s_start_step = g_mzarch_main.step_count;
    s_start_frame_ticks = g_gdg.total_elapsed.ticks;

    g_mutex_lock(&s_lock);
    memcpy(s_host_kbd, g_pio8255.keyboard_matrix, sizeof(s_host_kbd));
    /* Sken klávesnice hostitele, který ještě čeká mimo záznam, je
     * novější než matice: záznam ho převezme v prvním bodě B_f. */
    if (s_off_host_pending)
    {
        memcpy(s_host_kbd, s_off_host_kbd, sizeof(s_host_kbd));
        s_host_joy_dev = s_off_host_joy_dev;
        s_host_joy_state = s_off_host_joy_state;
    };
    replay_vkbd_take_locked();
    s_pending_reset = false;
    s_pending_autotype = false;
    g_free(s_pending_autotype_text);
    s_pending_autotype_text = NULL;
    /* Vstupy z UI čekající mimo záznam do záznamu nepatří. */
    replay_ui_off_clear_locked();
    replay_ui_hook_refresh_locked();
    s_status.outcome = REPLAY_OUTCOME_NONE;
    s_status.outcome_message[0] = '\0';
    s_status.desync_parts[0] = '\0';
    s_status.deviation[0] = '\0';
    s_status.leftover = (st_REPLAY_LEFTOVER){ false, false };
    g_strlcpy(s_status.path, r->path, sizeof(s_status.path));
    g_mutex_unlock(&s_lock);

    replay_set_mode(REPLAY_MODE_RECORDING);
    replay_joy_latch(true);
    replay_rec_sample_host_joystick();
    replay_rec_sample(REPLAY_AT_BOUNDARY, true);
    replay_rec_hash();
    replay_ckpt_begin(&r->ckpt);
    replay_ckpt_take();
    replay_publish();
    fprintf(stderr, "[REPLAY] recording to '%s' (hash interval %u frames)\n", r->path, s_rec->hash_interval);
    char disks[32];
    errbuf[0] = '\0';
    if (replay_media_needs_image_copy(s_rec, disks, sizeof(disks)))
    {
        g_snprintf(errbuf, errsize, s_image_copy_note, disks);
        baseui_show_message_tr(false, s_image_copy_note, disks);
    };
    return NULL;
}


/**
 * @brief Konec záznamu: závěrečný hash (jen na hranici), zápis souboru.
 * @param at_boundary true = stav je na hranici snímku (B_f nebo pauza na hranici).
 * @return NULL = uloženo, jinak chyba anglicky (v automatickém běhu ji ohlásí i replay_shutdown()).
 */
static const char *replay_rec_stop(bool at_boundary, char *errbuf, size_t errsize)
{
    s_rec->frames = replay_current_frame();
    if (at_boundary)
    {
        replay_rec_hash();
        s_rec->final_hash = true;
    };
    char path[REPLAY_STATUS_PATH_MAX];
    g_mutex_lock(&s_lock);
    g_strlcpy(path, s_status.path, sizeof(path));
    g_mutex_unlock(&s_lock);

    char *err = NULL;
    bool ok = replay_data_write(s_rec, path, &err);
    uint32_t frames = s_rec->frames;
    guint events = s_rec->events->len;
    replay_data_free(s_rec);
    s_rec = NULL;
    replay_ckpt_end();
    replay_joy_latch(false);
    g_mutex_lock(&s_lock);
    replay_vkbd_give_locked();
    g_mutex_unlock(&s_lock);
    replay_set_mode(REPLAY_MODE_OFF);
    replay_hist_wake();
    replay_publish();
    if (!ok)
    {
        g_snprintf(errbuf, errsize, "cannot save the replay: %s", err ? err : "?");
        g_free(err);
        if (s_rec_must_save) s_rec_lost = true;
        replay_publish_outcome(REPLAY_OUTCOME_ERROR, frames, errbuf, NULL, NULL);
        return errbuf;
    };
    char msg[REPLAY_STATUS_TEXT_MAX];
    g_snprintf(msg, sizeof(msg), "%u frames, %u events, saved to '%s'", frames, events, path);
    replay_publish_outcome(REPLAY_OUTCOME_RECORDED, frames, msg, NULL, NULL);
    return NULL;
}


/**
 * @brief Rewind při záznamu (paused smyčka): checkpoint, zkrácení záznamu.
 *
 * @param frames 0 = nejnovější checkpoint se snímkem menším než aktuální;
 *               jinak nejnovější aspoň o @p frames snímků zpět.
 * @return NULL = hotovo (emulace stojí na hranici snímku checkpointu),
 *         jinak důvod odmítnutí anglicky (záznam beze změny).
 */
static const char *replay_rec_rewind(uint32_t frames, char *errbuf, size_t errsize)
{
    uint32_t cur = replay_current_frame();
    if (frames == 0 && cur == 0) return "already at the start of the recording";
    uint32_t max_frame = (frames == 0) ? cur - 1 : (cur > frames ? cur - frames : 0);
    guint idx = 0;
    en_REPLAY_CKPT_FIND fr = replay_ckpt_ring_find(&s_ckpt, max_frame, g_media_writes, &idx);
    if (fr != REPLAY_CKPT_FOUND) return replay_ckpt_refusal(fr, idx, max_frame, errbuf, errsize);

    const st_REPLAY_CKPT *c = replay_ckpt_ring_get(&s_ckpt, idx);
    const char *e = replay_ckpt_load(c, errbuf, errsize);
    if (e) return e;
    replay_data_truncate(s_rec, c->events_len, c->hashes_len, c->media_len);
    s_cmthack_count = c->cmthack_count;
    memcpy(s_last_kbd, c->last_kbd, sizeof(s_last_kbd));
    memcpy(s_last_joy, c->last_joy, sizeof(s_last_joy));
    s_rec->rerecord_count++;
    uint32_t frame = c->frame;
    replay_ckpt_ring_truncate_after(&s_ckpt, idx);

    /* Čekající vstupy z UI patřily zahozené části. */
    g_mutex_lock(&s_lock);
    s_pending_reset = false;
    s_pending_autotype = false;
    g_free(s_pending_autotype_text);
    s_pending_autotype_text = NULL;
    g_mutex_unlock(&s_lock);

    replay_publish();
    fprintf(stderr, "[REPLAY] rewound the recording to frame %u (rerecord %u)\n", frame, s_rec->rerecord_count);
    return NULL;
}


/* ================================================================
 * Přehrávání (emu vlákno)
 * ================================================================ */

/** @brief Přejde do stavu odchýleno (jen poprvé). */
static void replay_deviate(const char *what)
{
    if (!s_play || s_deviated) return;
    s_deviated = true;
    g_mutex_lock(&s_lock);
    g_strlcpy(s_status.deviation, what ? what : "", sizeof(s_status.deviation));
    s_status.deviated = true;
    g_mutex_unlock(&s_lock);
    fprintf(stderr, "[REPLAY] playback deviated at frame %u: %s (hashes are no longer checked)\n",
            replay_current_frame(), what ? what : "?");
}


void replay_note_external_write(const char *what)
{
    if (s_hist_on)
    {
        replay_hist_note_cut("bp_action");
        return;
    };
    if (s_rec)
    {
        char *w = g_strdup_printf("unrecorded write: %s", what ? what : "?");
        replay_data_add_warning(s_rec, w);
        g_free(w);
    }
    else if (s_play)
    {
        replay_deviate(what);
    };
}


/** @brief Zapíše vstupy přehrávače do stroje (živý vstup tím přepíše). */
static void replay_play_apply_inputs(void)
{
    memcpy(g_pio8255.keyboard_matrix, s_play_kbd, sizeof(s_play_kbd));
    memcpy(s_fed_kbd, s_play_kbd, sizeof(s_fed_kbd));
    memset(g_pio8255.vkbd_matrix, 0xFF, sizeof(g_pio8255.vkbd_matrix));
#ifdef HAVE_JOY
    for (int d = 0; d < REPLAY_JOY_PORTS && d < JOY_DEVID_COUNT; d++)
    {
        /* Záznam už obsahuje i stisk z MCP; živý stisk z MCP přehrávání
         * přepíše stejně jako živou klávesnici. */
        g_joy.dev[d].state = s_play_joy[d];
        g_joy.dev[d].mcp_press = 0x00;
    };
#endif
}


/** @brief Provede jednu uloženou událost. */
static void replay_play_event(const st_REPLAY_EVENT *ev)
{
    switch (ev->kind)
    {
        case REPLAY_EV_KBD:
            memcpy(s_play_kbd, ev->kbd, sizeof(s_play_kbd));
            break;
        case REPLAY_EV_JOY:
            if (ev->joy_port < REPLAY_JOY_PORTS) s_play_joy[ev->joy_port] = ev->joy_state;
            break;
        case REPLAY_EV_AUTOTYPE:
            replay_apply_autotype(ev->text, ev->kd_ms, ev->ku_ms);
            break;
        case REPLAY_EV_RESET:
            s_internal_reset = true;
            mzarch_main_reset_now();
            s_internal_reset = false;
            break;
        case REPLAY_EV_CMT:
        {
            int op = replay_cmt_op_from_name(ev->cmd);
            if (op < 0)
            {
                replay_deviate("unknown tape operation in the replay");
                break;
            };
            /* Nahrávání na kazetu při přehrání do dočasného souboru, ne
             * do souboru uživatele: nahrávání bez cesty zůstane bez cesty,
             * s cestou dočasný soubor se stejnou příponou (WAV, nebo uložení
             * pásky po STOP); páska uložená do dočasného souboru hlásí
             * snapshotu a otisku stroje původní cestu
             * (replay_media_cmt_map_path()). */
            char *tmp = NULL;
            if (op == REPLAY_CMT_RECORD && ev->text && ev->text[0])
            {
                char *base = g_path_get_basename(ev->text);
                char *name = g_strdup_printf("record%d_%s", ++s_record_count, base);
                tmp = replay_media_tmp_file(name);
                if (tmp) replay_media_cmt_map_path(tmp, ev->text);
                g_free(name);
                g_free(base);
            };
            (void)replay_media_cmt_execute((en_REPLAY_CMT_OP)op, ev->arg, tmp);
            g_free(tmp);
            break;
        };
        case REPLAY_EV_CMTHACK:
            /* Spotřebuje replay_cmthack_playback() při instrukci CMT hacku. */
            break;
        case REPLAY_EV_UNICARD_NET:
            /* Fakt sítě karty: doručí ho bod B_f vrstvy hostitele hned za
             * bodem B_f záznamu vstupů (týž snímek jako při záznamu). */
            if (unicard_net_host_replay_push((en_UNICARD_NET_FACT)ev->net_fact, ev->net_id, ev->net_value, ev->data,
                                             ev->data_len) != 0)
            {
                replay_deviate("recorded Unicard network fact cannot be delivered");
            };
            break;
        case REPLAY_EV_DBG:
        {
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
            char *err = NULL;
            s_applying = true;
            bool ok = replay_dbg_execute(ev->cmd, ev->args_json, &err);
            s_applying = false;
            if (!ok)
            {
                char *w = g_strdup_printf("recorded %s failed: %s", ev->cmd ? ev->cmd : "?", err ? err : "?");
                replay_deviate(w);
                g_free(w);
            };
            g_free(err);
#endif
            break;
        };
        default:
            break;
    };
}


/** @brief Pořadí polohy v rámci snímku: d = 0, b = 1, p = 2. */
static int replay_at_order(en_REPLAY_EV_AT at)
{
    switch (at)
    {
        case REPLAY_AT_DRAIN: return 0;
        case REPLAY_AT_BOUNDARY: return 1;
        case REPLAY_AT_PAUSE:
        default: break;
    };
    return 2;
}


/**
 * @brief Provede události aktuálního snímku až do dané polohy včetně.
 *
 * Zároveň dožene starší neprovedené události (snímek < aktuální, nebo
 * dřívější poloha téhož snímku), aby se žádná neztratila.
 */
static void replay_play_events_at(en_REPLAY_EV_AT at)
{
    uint32_t f = replay_current_frame();
    while (s_play && s_ev_cursor < s_play->events->len)
    {
        const st_REPLAY_EVENT *ev = &g_array_index(s_play->events, st_REPLAY_EVENT, s_ev_cursor);
        if (ev->frame > f) break;
        /* Pořadí v rámci snímku: d, b, p. Událost pozdější polohy počká. */
        if (ev->frame == f && replay_at_order(ev->at) > replay_at_order(at)) break;
        s_ev_cursor++;
        replay_play_event(ev);
        if (!s_play) break;
    };
}


/** @brief Konec přehrávání: výsledek, pauza nebo žádost o konec procesu. */
/**
 * @brief Konec dohrávání seeku: vrátí rychlost před seekem.
 * @param pause true = zastavit na cíli (pauza s důvodem replay_seek).
 */
static void replay_seek_done(bool pause)
{
    if (!s_seeking) return;
    s_seeking = false;
    if (!s_seek_saved_max) emulator_max_speed(false);
    /* Hrající páska s cpu_boost si MAX SPEED drží sama. */
    cmt_cpu_boost_apply();
    if (pause)
    {
        g_emulator.pause_reason = EMU_PAUSE_REASON_REPLAY_SEEK;
        emulator_pause(true);
        fprintf(stderr, "[REPLAY] seek reached frame %u\n", replay_current_frame());
    };
}


/** @brief Začátek dohrávání na cíl seeku v MAX SPEED. */
static void replay_seek_begin(uint32_t target)
{
    if (!s_seeking) s_seek_saved_max = g_emulator.max_speed;
    s_seeking = true;
    s_seek_target = target;
    if (!g_emulator.max_speed) emulator_max_speed(true);
}


/**
 * @brief Záznam bez karty GIDE odpojil připojenou kartu uživatele a konec to ještě neohlásil.
 *
 * Nastaví replay_play_load_start(), bere si replay_play_protect_media(). Emu vlákno.
 */
static bool s_play_gide_card_off = false;


/**
 * @brief Ochrání vrácená média před programem ve stavu ze záznamu a zjistí, co říct uživateli.
 *
 * Kartu GIDE ohlásí jednou, a jen když je pořád odpojená (uživatel ji mohl během
 * přehrávání připojit sám).
 * @return Co zůstalo jinak než před přehráváním; replay_leftover_text() k tomu dá dovětek zprávy.
 * @pre Emu vlákno, emulace stojí, replay_media_restore() už proběhlo.
 */
static st_REPLAY_LEFTOVER replay_play_protect_media(void)
{
    const st_REPLAY_LEFTOVER left = {
        .media_protected = replay_media_set_protect(true),
        .gide_card_off = s_play_gide_card_off && !replay_media_gide_connected(),
    };
    s_play_gide_card_off = false;
    return left;
}


/**
 * @brief Přidá ke zprávě o konci přehrávání, co zůstalo jinak než před ním.
 * @param left Výsledek replay_play_protect_media().
 * @param[in,out] msg Zpráva (anglicky); dostane dovětky začínající středníkem, nebo nic.
 * @param size Velikost @p msg.
 */
static void replay_leftover_text(const st_REPLAY_LEFTOVER *left, char *msg, size_t size)
{
    if (left->media_protected) g_strlcat(msg, "; the disks are write-protected until you reset the machine", size);
    if (left->gide_card_off)
        g_strlcat(msg, "; the replay disconnected the GIDE card, connect it again in the GIDE (experimental) menu", size);
}


/**
 * @brief Ukončí přehrávání: vrátí média a nastavení uživatele a ohlásí výsledek.
 *
 * Stroj zůstane ve stavu z konce přehrávání, vrácená média se proto ochrání proti
 * zápisu (replay_play_protect_media()) a zpráva to řekne; řekne i to, že záznam odpojil
 * kartu GIDE. Platí to i po neúspěšném restartu, kdy média vrátil už on
 * a replay_media_restore() nic nedělá.
 * @param outcome Výsledek.
 * @param message Zpráva (anglicky).
 * @param parts   Rozjeté části u REPLAY_OUTCOME_DESYNC, jinak NULL.
 * @pre Emu vlákno, emulace stojí; s_play platí.
 * @post Režim REPLAY_MODE_OFF; kromě REPLAY_OUTCOME_STOPPED se emulace pozastaví (nebo
 *       skončí s --exit-at-replay-end).
 */
static void replay_play_finish(en_REPLAY_OUTCOME outcome, const char *message, const char *parts)
{
    uint32_t f = replay_current_frame();
    char text[REPLAY_STATUS_TEXT_MAX];
    replay_seek_done(false);
    replay_goto_finish();
    replay_data_free(s_play);
    s_play = NULL;
    replay_ckpt_end();
    replay_media_restore();
    const st_REPLAY_LEFTOVER left = replay_play_protect_media();
    g_strlcpy(text, message, sizeof(text));
    replay_leftover_text(&left, text, sizeof(text));
    message = text;
    /* síť karty dál živě (spojení ze záznamu padají jako při výpadku),
     * nastavení DHCP zase z INI */
    unicard_net_host_play_end();
    unicard_set_net_dhcp_override(NULL);
    replay_joy_latch(false);
    replay_set_mode(REPLAY_MODE_OFF);
    replay_hist_wake();
    replay_publish();
    replay_publish_outcome(outcome, f, message, parts, &left);

    if (outcome == REPLAY_OUTCOME_STOPPED) return;
    if (s_exit_at_end)
    {
        /* --exit-at-replay-end: konec běhu vyřídí automatizace (pauza
         * s důvodem exit, result.json, konec procesu). */
        bool desync = (outcome == REPLAY_OUTCOME_DESYNC);
        automation_request_exit(desync ? AUTOMATION_EXIT_REPLAY_DESYNC : AUTOMATION_EXIT_SUCCESS,
                                desync ? AUTOMATION_REASON_REPLAY_DESYNC : AUTOMATION_REASON_REPLAY_END,
                                message, NULL);
        return;
    };
    g_emulator.pause_reason = (outcome == REPLAY_OUTCOME_DESYNC) ? EMU_PAUSE_REASON_REPLAY_DESYNC
                                                                  : EMU_PAUSE_REASON_REPLAY_END;
    emulator_pause(true);
}


/**
 * @brief Porovná hash s řádkem záznamu.
 * @param[out] parts Rozjeté části oddělené čárkou ("" = shoda).
 */
static void replay_compare_hash(const st_REPLAY_HASH_ROW *want, char *parts, size_t size)
{
    st_REPLAY_HASH_ROW now;
    replay_compute_hash(&now, want->frame);
    parts[0] = '\0';
    for (int p = 0; p < REPLAY_HASH_PART_COUNT; p++)
    {
        /* Starší záznam část periph nemá - nic k porovnání. */
        if (p == REPLAY_HASH_PERIPH && want->part[p][0] == '\0') continue;
        if (strcmp(now.part[p], want->part[p]) != 0)
        {
            if (parts[0]) g_strlcat(parts, ",", size);
            g_strlcat(parts, replay_hash_part_name((en_REPLAY_HASH_PART)p), size);
        };
    };
    if (now.ticks != want->ticks)
    {
        if (parts[0]) g_strlcat(parts, ",", size);
        g_strlcat(parts, "time", size);
    };
}


/** @brief Ohlásí rozjetí a ukončí přehrávání. */
static void replay_play_desync(uint32_t f, const char *parts)
{
    char msg[REPLAY_STATUS_TEXT_MAX];
    g_snprintf(msg, sizeof(msg), "state differs at frame %u (%s)", f, parts);
    replay_play_finish(REPLAY_OUTCOME_DESYNC, msg, parts);
}


/**
 * @brief Jeden snímek přehrávání (bod B_f nebo start, kroky 1-6).
 */
static void replay_play_step(void)
{
    uint32_t f = replay_current_frame();
    bool last = !s_hist_on && (f >= s_play->frames);

    replay_play_events_at(REPLAY_AT_DRAIN);
    replay_play_events_at(REPLAY_AT_BOUNDARY);
    replay_play_apply_inputs();

    /* Periodický hash (na posledním snímku se závěrečným hashem se
     * porovná až stav po událostech p). */
    while (s_hash_cursor < s_play->hashes->len
           && g_array_index(s_play->hashes, st_REPLAY_HASH_ROW, s_hash_cursor).frame < f)
    {
        s_hash_cursor++;
    };
    if (s_hash_cursor < s_play->hashes->len && !(last && s_play->final_hash))
    {
        const st_REPLAY_HASH_ROW *want = &g_array_index(s_play->hashes, st_REPLAY_HASH_ROW, s_hash_cursor);
        if (want->frame == f)
        {
            s_hash_cursor++;
            if (!s_deviated)
            {
                char parts[REPLAY_STATUS_TEXT_MAX];
                replay_compare_hash(want, parts, sizeof(parts));
                if (parts[0])
                {
                    replay_play_desync(f, parts);
                    return;
                };
            };
        };
    };

    replay_play_events_at(REPLAY_AT_PAUSE);
    replay_play_apply_inputs();

    if (!last)
    {
        replay_publish();
        return;
    };

    if (s_play->final_hash && !s_deviated && s_hash_cursor < s_play->hashes->len)
    {
        const st_REPLAY_HASH_ROW *want = &g_array_index(s_play->hashes, st_REPLAY_HASH_ROW, s_play->hashes->len - 1);
        char parts[REPLAY_STATUS_TEXT_MAX];
        replay_compare_hash(want, parts, sizeof(parts));
        s_hash_cursor = s_play->hashes->len;
        if (parts[0])
        {
            replay_play_desync(f, parts);
            return;
        };
    };
    char msg[REPLAY_STATUS_TEXT_MAX];
    g_snprintf(msg, sizeof(msg), "end of the replay (%u frames)%s", s_play->frames,
               s_deviated ? ", deviated: hashes not checked after the deviation" : "");
    replay_play_finish(REPLAY_OUTCOME_ENDED, msg, NULL);
}


/**
 * @brief Nasadí média záznamu, načte startovní snapshot a vynuluje kurzory.
 *
 * Společné pro start přehrávání a restart při seeku zpět.
 *
 * @param d Záznam.
 * @param[out] out_touched true = došlo na načítání snapshotu, stroj se mohl změnit.
 * @param errbuf Buffer pro text chyby. @param errsize Velikost bufferu.
 * @return NULL = načteno; jinak chyba a média jsou vrácená podle INI. Selže-li až
 *         načtení snapshotu, může být stav stroje zčásti ze záznamu a volající musí
 *         ochránit média (replay_play_protect_media()); chyba přípravy médií stroj
 *         nemění a média vrátí.
 * @post Snímek 0, emulace stojí na hranici snímku. Odpojil-li snapshot připojenou kartu
 *       GIDE, ohlásí to konec přehrávání (s_play_gide_card_off).
 */
static const char *replay_play_load_start(const st_REPLAY_DATA *d, bool *out_touched, char *errbuf, size_t errsize)
{
    *out_touched = false;
    /* Obrazy médií před snapshotem: snapshot obnoví stav řadičů nad nimi. */
    const char *merr = replay_media_prepare(d, errbuf, errsize);
    if (merr) return merr;
    const bool card = replay_media_gide_connected();
    *out_touched = true;
    en_SNAPSHOT_RESULT sr = replay_snapshot_load(d->start_snapshot, d->start_snapshot_size);
    if (card && !replay_media_gide_connected()) s_play_gide_card_off = true;
    if (sr != SNAPSHOT_OK)
    {
        replay_media_restore();
        g_snprintf(errbuf, errsize, "start snapshot load failed: %s", snapshot_result_to_string(sr));
        return errbuf;
    };
    pio8255_set_autotype(NULL);
    /* Síť karty: od teď fakty jen ze záznamu, stav vrstvy ze startu záznamu. */
    if (unicard_net_host_play_begin(d->unicard_net_cable, d->unicard_net_state, d->unicard_net_state_size) != 0)
    {
        fprintf(stderr, "[REPLAY] invalid Unicard network state in the replay, starting without connections\n");
    };
    replay_play_set_unet_dhcp(d);
    s_ev_cursor = 0;
    s_hash_cursor = 0;
    s_cmthack_cursor = 0;
    s_record_count = 0;
    s_deviated = false;
    memset(s_play_kbd, 0xFF, sizeof(s_play_kbd));
    memset(s_play_joy, 0xFF, sizeof(s_play_joy));
    s_start_screens = (uint64_t)g_gdg.total_elapsed.screens;
    s_frame = 0;
    s_boundary_ticks = gdg_get_total_ticks();
    s_start_ticks = s_boundary_ticks;
    s_start_step = g_mzarch_main.step_count;
    s_start_frame_ticks = g_gdg.total_elapsed.ticks;
    return NULL;
}


/**
 * @brief Text modelu nebuzené sběrnice devbus pro manifest (`latch`, nebo `const:0xNN`).
 * @param buf  Výstup (nejméně 16 B).
 * @param size Velikost @p buf.
 */
static void replay_devbus_idle_text(char *buf, size_t size)
{
    if (devbus_bus_idle() == DEVBUS_IDLE_CONST)
    {
        g_snprintf(buf, size, "const:0x%02x", devbus_bus_idle_value());
    }
    else
    {
        g_strlcpy(buf, "latch", size);
    };
}


/**
 * @brief Varování při přehrání, když se model sběrnice devbus liší od záznamu.
 *
 * Politika kolize a model nebuzené sběrnice jsou konfigurace mimo
 * snapshot; při jiné hodnotě dá čtení sporného nebo nebuzeného portu jinou
 * hodnotu než při záznamu. Neblokuje: přidá varování k záznamu (počet ve
 * stavu replay) a vypíše ho na stderr. Záznam bez údaje (starší, jiná
 * platforma) se nekontroluje.
 *
 * @param d Načtený záznam.
 */
static void replay_play_check_devbus(st_REPLAY_DATA *d)
{
    if (!devbus_is_initialized()) return;
    char idle[16];
    replay_devbus_idle_text(idle, sizeof(idle));
    const char *pol = devbus_conflict_name(devbus_conflict_policy());
    if (d->devbus_conflict && strcmp(d->devbus_conflict, pol) != 0)
    {
        char *w = g_strdup_printf("the replay was recorded with devbus conflict policy '%s', this emulator uses '%s'; "
                                  "reads of a port with two bus drivers may differ", d->devbus_conflict, pol);
        fprintf(stderr, "[REPLAY] warning: %s\n", w);
        replay_data_add_warning(d, w);
        g_free(w);
    };
    if (d->devbus_bus_idle && strcmp(d->devbus_bus_idle, idle) != 0)
    {
        char *w = g_strdup_printf("the replay was recorded with devbus bus_idle '%s', this emulator uses '%s'; "
                                  "reads of an undriven port may differ", d->devbus_bus_idle, idle);
        fprintf(stderr, "[REPLAY] warning: %s\n", w);
        replay_data_add_warning(d, w);
        g_free(w);
    };
}


/**
 * @brief Ověří, že startovní snapshot má kartu GIDE právě tehdy, když ji má mít verze formátu.
 *
 * Verze určuje, která média záznam nese. Snapshot s kartou v záznamu bez ní by ji
 * připojil bez obrazů ze záznamu.
 * @param d Načtený záznam.
 * @param errbuf Buffer pro text chyby. @param errsize Velikost bufferu.
 * @return NULL = v pořádku; jinak text chyby v @p errbuf. Stroj ani média se nemění.
 */
static const char *replay_play_check_gide(const st_REPLAY_DATA *d, char *errbuf, size_t errsize)
{
    snapshot_io_t *io = snapshot_io_open_read_buffer(d->start_snapshot, d->start_snapshot_size);
    if (!io)
    {
        g_snprintf(errbuf, errsize, "cannot read the start snapshot of the replay");
        return errbuf;
    };
    const bool card = snapshot_io_entry_exists(io, "devices/gide.xml");
    snapshot_io_close(io);
    if (card == d->gide_connected) return NULL;
    g_snprintf(errbuf, errsize, "a replay of format version %u %s a start snapshot with the GIDE card", d->format_version,
               card ? "must not have" : "needs");
    return errbuf;
}


/** @brief Start přehrávání (paused smyčka). @return NULL = v pořádku, jinak chyba. */
static const char *replay_play_start(const st_REPLAY_REQ *r, char *errbuf, size_t errsize)
{
    char *err = NULL;
    st_REPLAY_DATA *d = replay_data_read(r->path, &err);
    if (!d)
    {
        g_snprintf(errbuf, errsize, "%s", err ? err : "cannot read the replay");
        g_free(err);
        return errbuf;
    };
    if (!d->platform || strcmp(d->platform, MZARCH_NAME) != 0)
    {
        g_snprintf(errbuf, errsize, "the replay is for '%s', this emulator is '%s'",
                   d->platform ? d->platform : "?", MZARCH_NAME);
        replay_data_free(d);
        return errbuf;
    };
    if (d->screen_ticks != (uint32_t)VIDEO_SCREEN_TICKS)
    {
        g_snprintf(errbuf, errsize, "the replay has %u ticks per frame, this emulator %u (other TV system?)",
                   d->screen_ticks, (unsigned)VIDEO_SCREEN_TICKS);
        replay_data_free(d);
        return errbuf;
    };
#ifndef MZ800EMU_CFG_DEBUGGER_ENABLED
    if (d->has_debugger_events)
    {
        replay_data_free(d);
        return "the replay contains debugger events; it needs a build with the debugger";
    };
#endif
#ifdef HAVE_JOY
    /* Port bez joysticku (NONE) čte 0FFh a rozhraní MZ-1X03 ho hlásí jako
     * odpojený - jiný typ by přehrání rozjel. Typ je volba INI, přehrání ho
     * nemění. */
    for (int p = 0; p < JOY_DEVID_COUNT && p < REPLAY_JOY_PORTS; p++)
    {
        if (d->joy_type[p] == REPLAY_JOY_TYPE_UNKNOWN) continue;
        bool rec_none = (d->joy_type[p] == JOY_TYPE_NONE);
        bool now_none = (g_joy.dev[p].type == JOY_TYPE_NONE);
        if (rec_none != now_none)
        {
            g_snprintf(errbuf, errsize, "joystick port %d was %s when recording, here it is %s; "
                       "change the joystick settings", p + 1, rec_none ? "not connected" : "connected",
                       now_none ? "not connected" : "connected");
            replay_data_free(d);
            return errbuf;
        };
    };
#endif
    const char *gerr = replay_play_check_gide(d, errbuf, errsize);
    if (gerr)
    {
        replay_data_free(d);
        return gerr;
    };
    replay_play_check_devbus(d);
    bool touched;
    const char *lerr = replay_play_load_start(d, &touched, errbuf, errsize);
    if (lerr)
    {
        if (touched)
        {
            const st_REPLAY_LEFTOVER left = replay_play_protect_media();
            replay_leftover_text(&left, errbuf, errsize);
            lerr = errbuf;
        };
        replay_data_free(d);
        return lerr;
    };
    s_play = d;
    replay_rtc_set_base(d->rtc_base, d->rtc_utc_offset);

    g_mutex_lock(&s_lock);
    s_status.outcome = REPLAY_OUTCOME_NONE;
    s_status.outcome_message[0] = '\0';
    s_status.desync_parts[0] = '\0';
    s_status.deviation[0] = '\0';
    s_status.leftover = (st_REPLAY_LEFTOVER){ false, false };
    s_status.deviated = false;
    g_strlcpy(s_status.path, r->path, sizeof(s_status.path));
    g_mutex_unlock(&s_lock);

    replay_set_mode(REPLAY_MODE_PLAYING);
    replay_joy_latch(true);
    fprintf(stderr, "[REPLAY] playing '%s' (%u frames)\n", r->path, d->frames);
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    if (freeze_count() > 0) replay_deviate("Freeze Bytes are active");
#endif
    replay_ckpt_begin(&r->ckpt);
    replay_play_step();
    if (s_play) replay_ckpt_take();
    replay_publish();
    return NULL;
}


/**
 * @brief Obnoví stav přehrávače z checkpointu (kurzory, vstupy, odchýlení).
 *
 * Checkpoint z hranice snímku (REPLAY_CKPT_F_AT_FRAME) může ležet před
 * událostmi téhož snímku, které vznikly až po něm: checkpoint osy historie
 * pořízený v bodě B_f a zápisy debuggeru nebo vstupy v pauze na téže
 * hranici (událost `p`). Původní běh je provedl hned v pauze, tedy před
 * první instrukcí dalšího snímku; přehrávání by je bez dohrání provedlo
 * až na další hranici, o snímek později. Proto se po obnově kurzorů
 * nevyřízené události snímku checkpointu provedou hned (stejné pořadí d,
 * b, p jako v bodě B_f). U checkpointu pořízeného až po událostech snímku
 * (přehrávání `.mzr`) nic nečeká a nic se neprovede.
 *
 * @param c Checkpoint, jehož stav se právě načetl.
 * @pre Emu vlákno, pauza, stroj ve stavu checkpointu, s_play platí.
 */
static void replay_play_restore_cursors(const st_REPLAY_CKPT *c)
{
    s_ev_cursor = c->ev_cursor;
    s_hash_cursor = c->hash_cursor;
    s_cmthack_cursor = c->cmthack_cursor;
    s_record_count = c->record_count;
    memcpy(s_play_kbd, c->play_kbd, sizeof(s_play_kbd));
    memcpy(s_play_joy, c->play_joy, sizeof(s_play_joy));
    s_deviated = c->deviated;
    g_mutex_lock(&s_lock);
    s_status.deviated = s_deviated;
    if (!s_deviated) s_status.deviation[0] = '\0';
    g_mutex_unlock(&s_lock);
    replay_play_apply_inputs();
    if (c->flags & REPLAY_CKPT_F_AT_FRAME)
    {
        /* události snímku checkpointu, které vznikly až po něm (viz výše);
         * fakty sítě karty doručil živý běh v témže bodě B_f hned za
         * checkpointem osy historie */
        replay_play_events_at(REPLAY_AT_PAUSE);
        replay_play_apply_inputs();
        unicard_net_host_play_flush();
    };
}


/**
 * @brief Přehrávání znovu od začátku (seek zpět bez použitelného checkpointu).
 *
 * Vrátí média podle INI a znovu nasadí čisté kopie ze záznamu, načte
 * startovní snapshot a provede snímek 0. Checkpointy se zahodí (patřily
 * obsahu médií, který už neplatí) a vznikne nový checkpoint snímku 0.
 * Vrácená média se tu nechrání: jsou zdrojem obrazů uložených jen hashem a stroj
 * do jejich výměny neprovede žádnou instrukci.
 *
 * @return NULL = hotovo; jinak chyba. Volající pak přehrávání ukončí
 *         (replay_play_finish()), tím se ochrání i vrácená média.
 */
static const char *replay_play_restart(char *errbuf, size_t errsize)
{
    replay_media_restore();
    bool touched;
    const char *e = replay_play_load_start(s_play, &touched, errbuf, errsize);
    if (e) return e;
    replay_ckpt_ring_clear(&s_ckpt);
    g_mutex_lock(&s_lock);
    s_status.deviated = false;
    s_status.deviation[0] = '\0';
    g_mutex_unlock(&s_lock);
    replay_play_step();
    if (s_play) replay_ckpt_take();
    fprintf(stderr, "[REPLAY] playback restarted from the beginning\n");
    return NULL;
}


/**
 * @brief Seek přehrávání (paused smyčka).
 *
 * @param target  Cílový snímek (za koncem se omezí na konec záznamu).
 * @param[out] out_run true = dohrávání běží (emulaci rozběhnout), false = už
 *                 stojí na cíli.
 * @return NULL = v pořádku, jinak chyba anglicky.
 */
static const char *replay_play_seek_from(uint32_t target, bool *out_run, int32_t *out_from,
                                         char *errbuf, size_t errsize);

static const char *replay_play_seek(uint32_t target, bool *out_run, char *errbuf, size_t errsize)
{
    return replay_play_seek_from(target, out_run, NULL, errbuf, errsize);
}


/**
 * @brief Seek přehrávání s údajem, odkud vyšel (goto).
 *
 * @param[out] out_from Volitelně: snímek načteného checkpointu, nebo
 *                 REPLAY_GOTO_FROM_RESTART (od začátku), nebo
 *                 REPLAY_GOTO_FROM_NONE (bez načtení, jen dohrání).
 *
 * Ostatní parametry a návrat jako replay_play_seek().
 */
static const char *replay_play_seek_from(uint32_t target, bool *out_run, int32_t *out_from,
                                         char *errbuf, size_t errsize)
{
    *out_run = false;
    if (out_from) *out_from = REPLAY_GOTO_FROM_NONE;
    if (target > s_play->frames) target = s_play->frames;
    uint32_t cur = replay_current_frame();
    bool at_boundary = replay_paused_at_boundary();
    if (target < cur || (target == cur && !at_boundary))
    {
        guint idx = 0;
        if (replay_ckpt_ring_find(&s_ckpt, target, g_media_writes, &idx) == REPLAY_CKPT_FOUND)
        {
            const st_REPLAY_CKPT *c = replay_ckpt_ring_get(&s_ckpt, idx);
            const char *e = replay_ckpt_load(c, errbuf, errsize);
            if (e)
            {
                /* Stav stroje už neodpovídá záznamu - přehrávání ukončit. */
                replay_play_finish(REPLAY_OUTCOME_ERROR, e, NULL);
                return e;
            };
            replay_play_restore_cursors(c);
            if (out_from) *out_from = (int32_t)c->frame;
            fprintf(stderr, "[REPLAY] playback back at checkpoint frame %u\n", c->frame);
        }
        else
        {
            if (out_from) *out_from = REPLAY_GOTO_FROM_RESTART;
            const char *e = replay_play_restart(errbuf, errsize);
            if (e)
            {
                replay_play_finish(REPLAY_OUTCOME_ERROR, e, NULL);
                return e;
            };
            if (!s_play) return NULL; /* skončilo hned na snímku 0 */
        };
    };
    if (replay_current_frame() < target)
    {
        replay_seek_begin(target);
        *out_run = true;
    };
    replay_publish();
    return NULL;
}


/**
 * @brief Rewind při přehrávání = seek na checkpoint před aktuálním snímkem.
 * @param frames 0 = o jeden checkpoint zpět, jinak aspoň o tolik snímků.
 */
static const char *replay_play_rewind(uint32_t frames, bool *out_run, char *errbuf, size_t errsize)
{
    uint32_t cur = replay_current_frame();
    if (frames != 0) return replay_play_seek(cur > frames ? cur - frames : 0, out_run, errbuf, errsize);
    if (cur == 0)
    {
        *out_run = false;
        return "already at the start of the replay";
    };
    guint idx = 0;
    en_REPLAY_CKPT_FIND fr = replay_ckpt_ring_find(&s_ckpt, cur - 1, g_media_writes, &idx);
    uint32_t target = (fr == REPLAY_CKPT_NONE) ? 0 : replay_ckpt_ring_get(&s_ckpt, idx)->frame;
    return replay_play_seek(target, out_run, errbuf, errsize);
}


/* ================================================================
 * Režim historie (osa v paměti na pozadí, krok zpět bez záznamu)
 *
 * Osa používá cesty záznamu a přehrávání: v poloze `live` ukazuje s_rec
 * na data osy (sběr vstupů jako při záznamu, bez hashů, bez souboru
 * a bez kopií médií), v poloze `past` s_play (přehrávání ze stejných dat).
 * g_replay_mode zůstává REPLAY_MODE_OFF, takže zákazy záznamu `.mzr` mimo
 * replay.c historie nespouští. Zásah, který přehrát nejde, osu ukončí
 * a v témže bodě začne novou (řez s důvodem); zásah v poloze `past`, který
 * se dá zaznamenat, zahodí budoucnost a osa pokračuje živě (zkrácení).
 * ================================================================ */

bool replay_hist_in_past(void)
{
    return g_atomic_int_get(&s_hist_past_flag) != 0;
}


bool replay_hist_active(void)
{
    return s_hist_on;
}


void replay_hist_wake(void)
{
    g_atomic_int_or((guint *)&g_replay_frame_hook, REPLAY_HOOK_HIST);
}


/** @brief Nastaví polohu `past` (i kopii pro jiná vlákna). */
static void replay_hist_set_past(bool past)
{
    s_hist_past = past;
    g_atomic_int_set(&s_hist_past_flag, past ? 1 : 0);
}


void replay_hist_note_cut(const char *reason)
{
    if (!g_atomic_int_get(&s_hist_on_flag)) return;
    /* první důvod platí (další zásahy téhož průchodu ho nepřepíšou) */
    (void)g_atomic_pointer_compare_and_exchange(&s_hist_cut, NULL, (gpointer)reason);
    replay_hist_wake();
}


/**
 * @brief Krok zpět: odloží živý stav sítě karty (jen poprvé od návratu do přítomnosti).
 *
 * Bod odložení je aktuální krok: volá se před načtením checkpointu osy,
 * kdy stroj stojí na konci osy (replay_tt_load_at_or_before(), goto,
 * přechod os řetězu).
 * @pre Emu vlákno, osa historie běží.
 */
static void replay_hist_net_park(void)
{
    if (unicard_net_host_hist_parked()) return;
    if (!unicard_net_host_hist_park()) return;
    s_net_park_step = g_mzarch_main.step_count;
    s_net_park_lost = false;
    s_net_park_calls = false;
}


/** @brief true = aktuální osa je nejnovější osa řetězu (nebo řetěz není). */
static bool replay_hist_cur_is_newest(void)
{
    return !s_hist_axes || s_hist_cur + 1 >= s_hist_axes->len;
}


/**
 * @brief Smí se vrátit odložený živý stav sítě karty v aktuálním bodě?
 * @param exact_only true = jen přesně v bodě odložení.
 * @return true = stroj je v bodě odložení na nejnovější ose (nebo za ním
 *         a modul od bodu odložení vrstvu nevolal).
 */
static bool replay_hist_net_can_keep(bool exact_only)
{
    if (!unicard_net_host_hist_parked() || s_net_park_lost || !replay_hist_cur_is_newest()) return false;
    const uint64_t step = g_mzarch_main.step_count;
    if (step == s_net_park_step) return true;
    return !exact_only && step > s_net_park_step && !s_net_park_calls;
}


/**
 * @brief Síť karty při opuštění minulosti osy: vrátí odložený živý stav, nebo výpadek.
 *
 * Pravidlo výpadku (pokračování z jiného bodu než z bodu odložení,
 * zahozené novější osy, zánik osy): odložené sokety se zavřou a spojení
 * minulosti padají (unicard_net_host_hist_unpark()). Bez odloženého stavu nic.
 * @param may_keep false = vždy výpadek (osa končí).
 * @pre Emu vlákno.
 */
static void replay_hist_net_leave_past(bool may_keep)
{
    if (!unicard_net_host_hist_parked()) return;
    const bool keep = may_keep && replay_hist_net_can_keep(false);
    unicard_net_host_hist_unpark(keep ? 1 : 0);
    if (!keep) fprintf(stderr, "[REPLAY] history: continuing from the past, Unicard network connections fail\n");
}


void replay_hist_net_note_call(void)
{
    if (g_mzarch_main.step_count >= s_net_park_step) s_net_park_calls = true;
}


void replay_hist_on_reset(void)
{
    /* reset provedený záznamem nebo přehráváním je událost osy */
    if (s_internal_reset) return;
    replay_hist_note_cut("reset");
}


/**
 * @brief Má osa historie běžet?
 * @param[out] why Proč ne ("disabled", "freeze", "mzr", "waiting"), jinak "".
 * @return true = osa má běžet.
 */
static bool replay_hist_wanted(const char **why)
{
#ifndef MZ800EMU_CFG_DEBUGGER_ENABLED
    *why = "disabled";
    return false;
#else
    if ((s_rec || s_play) && !s_hist_on)
    {
        *why = "mzr";
        return false;
    };
    if (freeze_count() > 0)
    {
        *why = "freeze";
        return false;
    };
#if HAVE_PIOZ80
    /* plotter MZ-1P16: jeho stav snapshot nenese */
    if (mz1p16_emu_get_active())
    {
        *why = "plotter";
        return false;
    };
#endif
    bool want = s_hist_mcp || (s_cfg_hist == REPLAY_HIST_ALWAYS)
                || ((s_cfg_hist == REPLAY_HIST_DEBUGGER) && TEST_DEBUGGER_ACTIVE);
    if (!want)
    {
        *why = "disabled";
        return false;
    };
    *why = "";
    return true;
#endif
}


/**
 * @brief Založí osu historie v aktuálním bodě.
 *
 * Vstupy z UI čekající mimo záznam se nejdřív provedou (patří před osu),
 * pak osa převezme matici klávesnice, zapíše vzorek vstupů a pořídí
 * počáteční checkpoint (s framebufferem; vynechá ho běžící autotype, pak
 * se start odloží). RTC Unicardu dostane základ z času hostitele.
 *
 * @param reason      Důvod začátku (statický řetězec).
 * @param at_boundary true = bod B_f (počáteční checkpoint na hranici snímku).
 * @return true = osa běží.
 * @pre Emu vlákno v pauze nebo v bodě B_f; !s_rec && !s_play.
 */
static bool replay_hist_start(const char *reason, bool at_boundary)
{
    if (g_pio8255.vkbd_autotype || CMT_TEST_RECORD)
    {
        s_hist_off_reason = "waiting";
        return false;
    };
    if (replay_ui_cmt_pending())
    {
        replay_ui_off_drain(true);
        replay_ui_cmt_drain(at_boundary ? REPLAY_AT_BOUNDARY : REPLAY_AT_PAUSE);
    };

    s_rec = replay_data_new();
    s_rec->platform = g_strdup(MZARCH_NAME);
    s_rec->screen_ticks = VIDEO_SCREEN_TICKS;
    GDateTime *now = g_date_time_new_now_local();
    char *base = g_date_time_format(now, "%Y-%m-%dT%H:%M:%S");
    int32_t utc_off = (int32_t)(g_date_time_get_utc_offset(now) / G_TIME_SPAN_SECOND);
    g_date_time_unref(now);
    replay_rtc_set_base(base, utc_off);
    g_free(base);
    s_cmthack_count = 0;
    s_start_screens = (uint64_t)g_gdg.total_elapsed.screens;
    s_frame = 0;
    s_start_ticks = gdg_get_total_ticks();
    /* mimo bod B_f neznáme čas poslední hranice: osa začíná mezi hranicemi */
    s_boundary_ticks = at_boundary ? s_start_ticks : 0;
    s_start_step = g_mzarch_main.step_count;
    s_start_frame_ticks = g_gdg.total_elapsed.ticks;
    s_hist_media_writes = g_media_writes;
    s_hist_begin_reason = reason;
    replay_unet_limit_reset();

    g_mutex_lock(&s_lock);
    memcpy(s_host_kbd, g_pio8255.keyboard_matrix, sizeof(s_host_kbd));
    if (s_off_host_pending)
    {
        memcpy(s_host_kbd, s_off_host_kbd, sizeof(s_host_kbd));
        s_host_joy_dev = s_off_host_joy_dev;
        s_host_joy_state = s_off_host_joy_state;
    };
    replay_vkbd_take_locked();
    replay_ui_off_clear_locked();
    replay_ui_hook_refresh_locked();
    g_mutex_unlock(&s_lock);

    s_hist_on = true;
    g_atomic_int_set(&s_hist_on_flag, 1);
    replay_hist_set_past(false);
    s_hist_cur_id = ++s_hist_axis_seq;
    if (s_hist_axes)
    {
        /* měkký řez: nová osa za zmrazenou (replay_hist_stop_ex(keep)) */
        g_ptr_array_add(s_hist_axes, g_new0(st_REPLAY_HIST_AXIS, 1));
        s_hist_cur = s_hist_axes->len - 1;
    };
    replay_joy_latch(true);
    replay_rec_sample_host_joystick();
    replay_rec_sample(REPLAY_AT_BOUNDARY, true);

    st_REPLAY_CKPT_CFG cfg = { (int)s_cfg_hist_interval, REPLAY_CKPT_MAX_COUNT, (int)s_cfg_hist_budget_mb };
    replay_ckpt_begin(&cfg);
    st_REPLAY_CKPT c;
    if (replay_ckpt_capture(&c, at_boundary ? REPLAY_CKPT_F_AT_FRAME : 0)) replay_ckpt_ring_push(&s_ckpt, &c);
    g_atomic_int_or((guint *)&g_replay_frame_hook, REPLAY_HOOK_HIST);
    s_hist_off_reason = "";
    replay_publish();
    return true;
}


/** @brief Uvolní osu řetězu. */
static void replay_hist_axis_free(gpointer p)
{
    st_REPLAY_HIST_AXIS *a = (st_REPLAY_HIST_AXIS *)p;
    if (!a) return;
    replay_data_free(a->data);
    replay_ckpt_ring_free(&a->ckpt);
    if (a->rtc_base) g_date_time_unref(a->rtc_base);
    g_free(a);
}


/** @brief Zahodí řetěz os (zůstane jen místo aktuální osy, nebo nic). */
static void replay_hist_chain_free(void)
{
    if (s_hist_axes) g_ptr_array_free(s_hist_axes, TRUE);
    s_hist_axes = NULL;
    s_hist_cur = 0;
}


/** @brief Počet os řetězu (aspoň 1 při běžící ose). */
static guint replay_hist_axes_len(void)
{
    return s_hist_axes ? s_hist_axes->len : (s_hist_on ? 1u : 0u);
}


/**
 * @brief Uloží aktuální osu z proměnných modulu do její položky řetězu.
 *
 * Proměnné osy pak nic nevlastní (s_play NULL, s_ckpt prázdný,
 * s_rtc_base NULL).
 *
 * @param end_reason Důvod hranice za osou (měkký řez) nebo NULL = beze změny.
 * @pre Osa v poloze past (konec známý), s_hist_axes existuje.
 */
static void replay_hist_save_cur(const char *end_reason)
{
    st_REPLAY_HIST_AXIS *a = (st_REPLAY_HIST_AXIS *)g_ptr_array_index(s_hist_axes, s_hist_cur);
    a->data = s_play;
    s_play = NULL;
    a->ckpt = s_ckpt;
    memset(&s_ckpt, 0, sizeof(s_ckpt));
    a->ckpt_interval = s_ckpt_interval;
    a->start_screens = s_start_screens;
    a->start_ticks = s_start_ticks;
    a->start_step = s_start_step;
    a->start_frame_ticks = s_start_frame_ticks;
    a->rtc_base = s_rtc_base;
    a->rtc_utc_offset = s_rtc_utc_offset;
    s_rtc_base = NULL;
    a->begin_reason = s_hist_begin_reason;
    if (end_reason) a->end_reason = end_reason;
    a->end_step = s_hist_end_step;
    a->end_ticks = s_hist_end_ticks;
    a->end_frame = s_hist_end_frame;
    a->cmthack_count = s_cmthack_count;
    a->id = s_hist_cur_id;
}


/**
 * @brief Převezme osu @p i řetězu do proměnných modulu (poloha past).
 *
 * Kurzory přehrávání nastaví až načtení checkpointu (replay_ckpt_load(),
 * replay_play_restore_cursors()).
 *
 * @pre Proměnné aktuální osy už uložené (replay_hist_save_cur()).
 */
static void replay_hist_load_axis(guint i)
{
    st_REPLAY_HIST_AXIS *a = (st_REPLAY_HIST_AXIS *)g_ptr_array_index(s_hist_axes, i);
    s_play = a->data;
    a->data = NULL;
    s_ckpt = a->ckpt;
    memset(&a->ckpt, 0, sizeof(a->ckpt));
    s_ckpt_interval = a->ckpt_interval;
    s_start_screens = a->start_screens;
    s_start_ticks = a->start_ticks;
    s_start_step = a->start_step;
    s_start_frame_ticks = a->start_frame_ticks;
    replay_rtc_assign_base(a->rtc_base);
    s_rtc_utc_offset = a->rtc_utc_offset;
    a->rtc_base = NULL;
    s_hist_begin_reason = a->begin_reason;
    s_hist_end_step = a->end_step;
    s_hist_end_ticks = a->end_ticks;
    s_hist_end_frame = a->end_frame;
    s_cmthack_count = a->cmthack_count;
    s_hist_cur_id = a->id;
    s_hist_cur = i;
    s_deviated = false;
    s_record_count = 0;
    replay_hist_set_past(true);
}


/** @brief Začátek osy @p i (číslo kroku prvního checkpointu, jinak start). */
static uint64_t replay_hist_axis_begin(guint i)
{
    if (!s_hist_axes || i == s_hist_cur)
        return s_ckpt.count ? replay_ckpt_ring_get(&s_ckpt, 0)->step : s_start_step;
    const st_REPLAY_HIST_AXIS *a = (const st_REPLAY_HIST_AXIS *)g_ptr_array_index(s_hist_axes, i);
    return a->ckpt.count ? replay_ckpt_ring_get(&a->ckpt, 0)->step : a->start_step;
}


static void replay_hist_enter_past(void);
static void replay_hist_vkbd_restore(void);


/**
 * @brief Přepne aktuální osu na osu @p i řetězu (bez načtení stavu).
 * @pre Emu vlákno v pauze, osa běží, i < počet os.
 */
static void replay_hist_switch(guint i)
{
    if (!s_hist_axes || i == s_hist_cur) return;
    if (!s_hist_past) replay_hist_enter_past();
    replay_hist_save_cur(NULL);
    replay_hist_load_axis(i);
}


/** @brief Zahodí osy novější než aktuální (zásah v minulosti starší osy). */
static void replay_hist_drop_newer(void)
{
    if (!s_hist_axes || s_hist_cur + 1 >= s_hist_axes->len) return;
    /* živý stav sítě patřil konci nejnovější osy */
    s_net_park_lost = true;
    g_ptr_array_remove_range(s_hist_axes, s_hist_cur + 1, s_hist_axes->len - (s_hist_cur + 1));
}


/**
 * @brief Rozpočet řetězu: paměť všech os <= history_budget_mb, nad ním zahodí nejstarší osy celé.
 * @pre Emu vlákno.
 */
static void replay_hist_chain_budget(void)
{
    if (!s_hist_axes || s_hist_axes->len < 2 || !s_hist_cur) return;
    const size_t budget = (size_t)s_cfg_hist_budget_mb * 1024u * 1024u;
    if (!budget) return;
    size_t total = replay_ckpt_ring_total_bytes(&s_ckpt);
    for (guint i = 0; i < s_hist_axes->len; i++)
    {
        if (i == s_hist_cur) continue;
        total += replay_ckpt_ring_total_bytes(&((st_REPLAY_HIST_AXIS *)g_ptr_array_index(s_hist_axes, i))->ckpt);
    };
    while (total > budget && s_hist_cur > 0)
    {
        st_REPLAY_HIST_AXIS *a = (st_REPLAY_HIST_AXIS *)g_ptr_array_index(s_hist_axes, 0);
        size_t b = replay_ckpt_ring_total_bytes(&a->ckpt);
        total = (total > b) ? total - b : 0;
        g_ptr_array_remove_index(s_hist_axes, 0);
        s_hist_cur--;
    };
}


/** @brief Co replay_hist_stop_ex() udělá s osou a řetězem. */
typedef enum en_REPLAY_HIST_STOP
{
    REPLAY_HIST_STOP_FREE_ALL = 0, /**< Osa i celý řetěz se uvolní (tvrdý řez, vypnutí). */
    REPLAY_HIST_STOP_FREEZE,       /**< Osa se zmrazí do řetězu (měkký řez, další osa začne hned za ní). */
    REPLAY_HIST_STOP_DROP_CUR      /**< Jen aktuální (prázdná) osa se uvolní, starší osy zůstanou. */
} en_REPLAY_HIST_STOP;


/**
 * @brief Ukončí osu historie.
 *
 * @param why  Důvod, proč osa neběží (pro stav), statický řetězec; u
 *             REPLAY_HIST_STOP_FREEZE důvod hranice za osou.
 * @param mode en_REPLAY_HIST_STOP.
 * @pre Emu vlákno; u REPLAY_HIST_STOP_FREEZE osa v poloze past (konec známý).
 */
static void replay_hist_stop_ex(const char *why, en_REPLAY_HIST_STOP mode)
{
    if (!s_hist_on) return;
    /* osa končí: stroj (v minulosti nebo po zásahu) nenavazuje na sokety */
    replay_hist_net_leave_past(false);
    const bool keep = (mode == REPLAY_HIST_STOP_FREEZE);
    if (mode == REPLAY_HIST_STOP_DROP_CUR && s_hist_axes)
    {
        st_REPLAY_DATA *d = s_hist_past ? s_play : s_rec;
        s_rec = NULL;
        s_play = NULL;
        replay_data_free(d);
        replay_ckpt_end();
        g_ptr_array_remove_index(s_hist_axes, s_hist_cur);
        s_hist_cur = s_hist_axes->len ? s_hist_axes->len - 1 : 0;
    }
    else if (keep)
    {
        if (!s_hist_axes)
        {
            s_hist_axes = g_ptr_array_new_with_free_func(replay_hist_axis_free);
            g_ptr_array_add(s_hist_axes, g_new0(st_REPLAY_HIST_AXIS, 1));
            s_hist_cur = 0;
        };
        replay_hist_save_cur(why);
        s_ckpt_interval = 0;
    }
    else
    {
        st_REPLAY_DATA *d = s_hist_past ? s_play : s_rec;
        s_rec = NULL;
        s_play = NULL;
        replay_data_free(d);
        replay_ckpt_end();
        replay_hist_chain_free();
    };
    s_rec = NULL;
    s_play = NULL;
    replay_joy_latch(false);
    replay_rtc_set_base(NULL, 0);
    if (s_hist_past) replay_hist_vkbd_restore();
    g_mutex_lock(&s_lock);
    replay_vkbd_give_locked();
    g_mutex_unlock(&s_lock);
    s_hist_on = false;
    g_atomic_int_set(&s_hist_on_flag, 0);
    replay_hist_set_past(false);
    s_hist_off_reason = why;
    s_hist_end_armed = false;
    replay_publish();
}


/**
 * @brief Ukončí osu historie (data a checkpointy se uvolní, i celý řetěz).
 * @param why Důvod, proč osa neběží (pro stav), statický řetězec.
 * @pre Emu vlákno.
 */
static void replay_hist_stop(const char *why)
{
    replay_hist_stop_ex(why, REPLAY_HIST_STOP_FREE_ALL);
}


/**
 * @brief Poloha `live` -> `past` (před načtením checkpointu kroku zpět).
 *
 * Konec osy je aktuální bod; data osy se začnou číst jako přehrávání.
 * @pre Emu vlákno v pauze, osa v poloze `live`.
 */
static void replay_hist_enter_past(void)
{
    s_hist_end_step = g_mzarch_main.step_count;
    s_hist_end_ticks = gdg_get_total_ticks();
    s_hist_end_frame = replay_current_frame();
    s_rec->frames = s_hist_end_frame;
    s_play = s_rec;
    s_rec = NULL;
    s_deviated = false;
    s_record_count = 0;
    memcpy(s_hist_vkbd, g_pio8255.vkbd_matrix, sizeof(s_hist_vkbd));
    replay_hist_set_past(true);
}


/**
 * @brief Vrátí do `vkbd_matrix` klávesy držené z MCP před vstupem do minulosti.
 *
 * Přehrávání osy `vkbd_matrix` maže. Vrátí se jen klávesy, které program
 * drží i v tomto bodě minulosti: výsledná matice se tak uprostřed snímku
 * nezmění a uvolnění z MCP dál platí. Klávesa stisknutá až později patří
 * k zahozené budoucnosti. Každá se vrátí jen jednou (`s_hist_vkbd` se
 * vyprázdní), aby další volání nepřepsalo uvolnění, které přišlo mezitím.
 *
 * @pre Emu vlákno, osa v poloze past.
 */
static void replay_hist_vkbd_restore(void)
{
    uint8_t eff[REPLAY_KBD_COLS];
    replay_effective_kbd(eff);
    for (int i = 0; i < REPLAY_KBD_COLS; i++) g_pio8255.vkbd_matrix[i] &= (uint8_t)(s_hist_vkbd[i] | eff[i]);
    memset(s_hist_vkbd, 0xFF, sizeof(s_hist_vkbd));
}


/**
 * @brief Zásah v minulosti zahodil historii (pro oznámení v GUI, st_REPLAY_HIST_STATUS.drops).
 * @param reason "truncated" (zahozena historie za aktuálním bodem) nebo důvod řezu (celá osa); statický řetězec.
 * @pre Emu vlákno, osa v poloze `past`.
 */
static void replay_hist_note_drop(const char *reason)
{
    s_hist_drops++;
    s_hist_drop_reason = reason;
}


/**
 * @brief Poloha `past` -> `live` v aktuálním bodě.
 *
 * Konec osy (Continue dojel do prvního bodu B_f za koncem) nebo zásah
 * v minulosti: události za kurzorem a checkpointy za aktuálním krokem se
 * zahodí, sběr vstupů pokračuje jako při záznamu.
 *
 * @pre Emu vlákno, osa v poloze `past`.
 */
static void replay_hist_go_live(void)
{
    /* starší osa pokračuje živě: zásahy novějších os se nezopakují */
    replay_hist_drop_newer();
    /* síť karty: v bodě odložení dál živé sokety, jinak výpadek */
    replay_hist_net_leave_past(true);
    st_REPLAY_DATA *d = s_play;
    replay_data_truncate(d, s_ev_cursor, d->hashes->len, d->media->len);
    guint keep = 0;
    bool any = false;
    for (guint i = 0; i < s_ckpt.count; i++)
    {
        if (replay_ckpt_ring_get(&s_ckpt, i)->step > g_mzarch_main.step_count) break;
        keep = i;
        any = true;
    };
    if (any) replay_ckpt_ring_truncate_after(&s_ckpt, keep);
    else replay_ckpt_ring_clear(&s_ckpt);
    replay_hist_vkbd_restore();
    memcpy(s_last_kbd, s_play_kbd, sizeof(s_last_kbd));
    memcpy(s_last_joy, s_play_joy, sizeof(s_last_joy));
    s_cmthack_count = (int)s_cmthack_cursor;
    s_rec = d;
    s_play = NULL;
    replay_hist_set_past(false);
    replay_publish();
}


void replay_hist_live_from_here(void)
{
    if (!s_hist_on || !s_hist_past) return;
    replay_hist_note_drop("truncated");
    replay_hist_go_live();
}


/** @brief true = z UI čeká zásah, který se zaznamenává (reset, autotype, kazeta). */
static bool replay_hist_input_pending(void)
{
    g_mutex_lock(&s_lock);
    bool any = s_pending_reset || s_pending_autotype || !g_queue_is_empty(&s_ui_cmt);
    g_mutex_unlock(&s_lock);
    return any;
}


/**
 * @brief Údržba osy historie (bod B_f a smyčka pauzy).
 *
 * Řez (čekající zásah, zápis na médium), start a konec osy podle
 * nastavení, zásah z UI v poloze `past` (zkrácení a dál živě). Bez bitu
 * REPLAY_HOOK_HIST jedno čtení.
 *
 * @param at_boundary true = bod B_f, false = pauza.
 * @pre Emu vlákno.
 */
/**
 * @brief Měkký řez (E3b): zásah jen do stavu stroje v pauze, hranici osy lze přejít.
 * @param reason Důvod řezu.
 * @return true = osa se zmrazí do řetězu; false = tvrdý řez (minulost pryč).
 */
static bool replay_hist_soft_cut(const char *reason)
{
    return strcmp(reason, "state_changed") == 0;
}


static void replay_hist_service(bool at_boundary)
{
    if (!(g_atomic_int_get(&g_replay_frame_hook) & REPLAY_HOOK_HIST)) return;
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* operace kroku zpět si osu řídí sama (načtení, dojíždění) */
    if (timetravel_busy()) return;
#endif
    bool here = at_boundary || replay_paused_at_boundary();
    if (s_hist_on)
    {
        if (g_media_writes != s_hist_media_writes)
        {
            (void)g_atomic_pointer_compare_and_exchange(&s_hist_cut, NULL, (gpointer) "media_written");
        };
        const char *cut = (const char *)g_atomic_pointer_get(&s_hist_cut);
        if (cut && replay_hist_soft_cut(cut) && !at_boundary)
        {
            /* Měkký řez (E3b): osa se zmrazí s koncem v aktuálním bodě
             * a nová začne hned za ní; krok zpět přes hranici vrátí stav
             * před zásahem. V minulosti napřed zkrátit (budoucnost pryč). */
            g_atomic_pointer_set(&s_hist_cut, NULL);
            if (s_hist_past)
            {
                replay_hist_note_drop("truncated");
                replay_hist_go_live();
            };
            if (g_mzarch_main.step_count == s_start_step)
            {
                /* prázdná osa (zásah hned za zásahem na témže místě): zahodit,
                 * zásahy splynou do jedné hranice */
                replay_hist_stop_ex(cut, s_hist_axes ? REPLAY_HIST_STOP_DROP_CUR : REPLAY_HIST_STOP_FREE_ALL);
            }
            else
            {
                replay_hist_enter_past();
                replay_hist_stop_ex(cut, REPLAY_HIST_STOP_FREEZE);
            };
            s_hist_cuts++;
            const char *why;
            if (!replay_hist_wanted(&why) || !replay_hist_start(cut, here)) replay_hist_chain_free();
            replay_hist_chain_budget();
        }
        else if (cut)
        {
            g_atomic_pointer_set(&s_hist_cut, NULL);
            if (s_hist_past) replay_hist_note_drop(cut);
            replay_hist_stop(cut);
            s_hist_cuts++;
            const char *why;
            if (replay_hist_wanted(&why)) (void)replay_hist_start(cut, here);
        }
        else if (s_hist_past && replay_hist_input_pending())
        {
            replay_hist_note_drop("truncated");
            replay_hist_go_live();
        };
        if (s_hist_axes && at_boundary) replay_hist_chain_budget();
    };
    const char *why;
    bool want = replay_hist_wanted(&why);
    if (want && !s_hist_on && !s_rec && !s_play) (void)replay_hist_start("start", here);
    else if (!want && s_hist_on) replay_hist_stop(why);
    else if (!want) s_hist_off_reason = why;
    /* Bez osy bit háčku zůstane jen při čekání na konec Freeze Bytes,
     * autotype nebo nahrávání na kazetu (přepočet v každém bodě B_f). */
    if (!s_hist_on)
    {
        g_atomic_pointer_set(&s_hist_cut, NULL);
        bool keep = want || (strcmp(s_hist_off_reason, "freeze") == 0) || (strcmp(s_hist_off_reason, "waiting") == 0)
                    || (strcmp(s_hist_off_reason, "plotter") == 0);
        if (!keep) g_atomic_int_and((guint *)&g_replay_frame_hook, ~(guint)REPLAY_HOOK_HIST);
    };
}


#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
/**
 * @brief Důvod řezu pro příkaz debuggeru třídy FORBIDDEN.
 * @param cmd Příkaz.
 * @return Statický řetězec.
 */
static const char *replay_hist_forbidden_reason(en_DBGAPI_CMD cmd)
{
    switch (cmd)
    {
        case DBGAPI_CMD_SNAPSHOT_LOAD_BUFFER:
        case DBGAPI_CMD_SNAPSHOT_LOAD_FILE:
            return "snapshot_loaded";
        case DBGAPI_CMD_SETTINGS_SET:
        case DBGAPI_CMD_PLATFORM_SET:
        case DBGAPI_CMD_CMT_HACK_SET:
        case DBGAPI_CMD_CMT_SET_PROPERTY:
        case DBGAPI_CMD_CMT_LOAD_DIRECTLY:
            return "settings_changed";
        case DBGAPI_CMD_MEDIA_INSERT:
        case DBGAPI_CMD_MEDIA_EJECT:
        case DBGAPI_CMD_PERIPH_ATTACH:
        case DBGAPI_CMD_PERIPH_DETACH:
        case DBGAPI_CMD_CMT_OPEN:
        case DBGAPI_CMD_CMT_SAVE:
        case DBGAPI_CMD_CMT_TAPE_ANALYZE_APPLY:
        case DBGAPI_CMD_CMT_TAPE_BLOCK_SPEED:
        case DBGAPI_CMD_CMT_TAPE_CONVERT_BLOCK:
        case DBGAPI_CMD_CMT_TAPE_DELETE_BLOCKS:
        case DBGAPI_CMD_CMT_TAPE_IMPORT:
        case DBGAPI_CMD_CMT_TAPE_INFO_SET:
        case DBGAPI_CMD_CMT_TAPE_MOVE_BLOCK:
            return "device_changed";
        case DBGAPI_CMD_FREEZE_ADD:
            return "freeze";
        default:
            break;
    };
    return "state_changed";
}
#endif


void replay_hist_get_status(st_REPLAY_HIST_STATUS *out)
{
    replay_publish();
    g_mutex_lock(&s_lock);
    *out = s_status.hist;
    g_mutex_unlock(&s_lock);
}


const char *replay_hist_config(int enabled, int budget_mb, int interval, bool truncate_here, int setting,
                               char *errbuf, size_t errsize)
{
    (void)errbuf;
    (void)errsize;
    if (setting > REPLAY_HIST_ALWAYS) return "setting must be OFF, DEBUGGER or ALWAYS";
    if (budget_mb > REPLAY_CKPT_MAX_BUDGET_MB) return "budget_mb must be in range 1..4096";
    if (interval > 100000) return "interval must be in range 1..100000";
    if (truncate_here)
    {
        if (!s_hist_on || !s_hist_past) return "the machine is not in the past of the history";
        if (!EMULATOR_TEST_PAUSED) return "truncate_here needs a pause";
    };
    if (enabled >= 0) s_hist_mcp = (enabled != 0);
    if (setting >= 0) s_cfg_hist = setting;
    if (budget_mb > 0)
    {
        s_cfg_hist_budget_mb = (unsigned)budget_mb;
        if (s_hist_on) replay_ckpt_ring_set_limits(&s_ckpt, (size_t)budget_mb * 1024u * 1024u, REPLAY_CKPT_DENSE);
    };
    if (interval > 0)
    {
        s_cfg_hist_interval = (unsigned)interval;
        if (s_hist_on) s_ckpt_interval = (uint32_t)interval;
    };
    if (truncate_here)
    {
        replay_hist_note_drop("truncated");
        replay_hist_go_live();
    };
    replay_hist_wake();
    replay_hist_service(false);
    replay_publish();
    return NULL;
}


/**
 * @brief Osa historie v poloze live: vstupy z UI v cestě mimo záznam.
 *
 * Zbývají jen nové prodlevy autotype (klávesnice, VKBD, autotype a kazeta
 * jdou cestou záznamu). Provedou se; změna prodlev za běžícího autotype je
 * řez (záznam prodlevy nenese).
 * @pre Emu vlákno, osa v poloze live.
 */
static void replay_hist_off_inputs(void)
{
    g_mutex_lock(&s_lock);
    bool delays = s_pending_delays;
    uint32_t dkd = s_pending_delay_kd_ms, dku = s_pending_delay_ku_ms;
    s_pending_delays = false;
    replay_ui_hook_refresh_locked();
    g_mutex_unlock(&s_lock);
    if (!delays) return;
    if (g_pio8255.vkbd_autotype) replay_hist_note_cut("settings_changed");
    pio8255_autotype_set_key_down_ms((double)dkd);
    pio8255_autotype_set_key_up_ms((double)dku);
}


/* ================================================================
 * Krok zpět (timetravel.h): osa přehrávání adresovaná číslem kroku
 * ================================================================ */

/**
 * @brief Poloha past za koncem osy: konec osy posunout na aktuální krok.
 *
 * V poloze past se za `end_step` stroj chová živě a do záznamu se přepne
 * až v prvním bodě B_f; do té doby žádné vstupy nevznikly (vstup by osu
 * přepnul do live hned), takže osa tyto kroky umí přehrát. Bez posunu by
 * návrat zpět zapomněl kroky za starým koncem (záložka, předchozí poloha).
 * Na starší ose řetězu (běh hranici přejel) zahodí novější osy.
 *
 * @pre Emu vlákno.
 */
static void replay_hist_extend_end(void)
{
    if (!s_hist_on || !s_hist_past || g_mzarch_main.step_count <= s_hist_end_step) return;
    /* za koncem starší osy řetězu (běh hranici přejel, zásah se nezopakoval):
     * novější osy už nenavazují */
    replay_hist_drop_newer();
    s_hist_end_step = g_mzarch_main.step_count;
    s_hist_end_ticks = gdg_get_total_ticks();
    s_hist_end_frame = replay_current_frame();
    if (s_play) s_play->frames = s_hist_end_frame;
}


bool replay_tt_info(st_REPLAY_TT_INFO *out)
{
    replay_hist_extend_end();
    memset(out, 0, sizeof(*out));
    out->reason = "no_history";
    out->source = "none";
    if (s_hist_on)
    {
        /* zásah, na který osa ještě nezareagovala (zápis na médium, řez
         * čekající na pauzu): vyřídit teď, krok zpět pak začne na nové ose */
        replay_hist_service(false);
    };
    if (s_hist_on)
    {
        out->source = "history";
        out->frame = replay_current_frame();
        out->end_frame = s_hist_past ? s_hist_end_frame : out->frame;
        out->checkpoints = s_ckpt.count;
        if (!s_ckpt.count)
        {
            out->reason = "start";
            return false;
        };
        out->begin_step = replay_ckpt_ring_get(&s_ckpt, 0)->step;
        out->begin_ticks = replay_ckpt_ring_get(&s_ckpt, 0)->ticks;
        out->end_step = s_hist_past ? s_hist_end_step : g_mzarch_main.step_count;
        if (s_hist_axes && s_hist_cur + 1 < s_hist_axes->len)
        {
            /* řetěz os: konec nejnovější osy */
            out->end_step = ((const st_REPLAY_HIST_AXIS *)g_ptr_array_index(s_hist_axes, s_hist_axes->len - 1))->end_step;
        };
        if (s_hist_axes && s_hist_cur > 0)
        {
            /* řetěz os (E3b): začátek nejstarší osy */
            const st_REPLAY_HIST_AXIS *a = (const st_REPLAY_HIST_AXIS *)g_ptr_array_index(s_hist_axes, 0);
            if (a->ckpt.count)
            {
                out->begin_step = replay_ckpt_ring_get(&a->ckpt, 0)->step;
                out->begin_ticks = replay_ckpt_ring_get(&a->ckpt, 0)->ticks;
            };
        };
        out->available = true;
        out->reason = "";
        return true;
    };
    if (!s_rec && !s_play) out->reason = s_hist_off_reason[0] ? s_hist_off_reason : "no_history";
    if (!s_play) return false;
    out->source = "mzr_play";
    out->end_step = UINT64_MAX;
    out->begin_step = s_start_step;
    out->begin_ticks = s_start_ticks;
    out->end_frame = s_play->frames;
    out->frame = replay_current_frame();
    out->checkpoints = s_ckpt.count;
    if (s_deviated)
    {
        out->reason = "deviated";
        return false;
    };
    out->available = true;
    out->reason = "";
    return true;
}


const char *replay_tt_load_at_or_before(uint64_t step, uint64_t *out_loaded_step, bool *out_callstack,
                                        char *errbuf, size_t errsize)
{
    if (out_loaded_step) *out_loaded_step = g_mzarch_main.step_count;
    if (out_callstack) *out_callstack = false;
    if (s_hist_on && !s_hist_past) replay_hist_enter_past();
    replay_hist_extend_end();
    if (s_hist_on && s_hist_axes && s_hist_axes->len > 1)
    {
        /* řetěz os (E3b): osa s posledním začátkem <= cíl (krok na hranici
         * patří novější ose), před začátkem řetězu nejstarší */
        guint want = 0;
        for (guint i = 0; i < s_hist_axes->len; i++)
        {
            if (replay_hist_axis_begin(i) <= step) want = i;
        };
        if (want != s_hist_cur) replay_hist_switch(want);
    };
    if (!s_play) return "no replay is playing";
    if (s_deviated) return "the playback deviated";
    if (step < s_start_step) step = s_start_step;

    /* Nejnovější checkpoint s číslem kroku <= cíl. Po zápisu na médium je
     * checkpoint nepoužitelný (kopie médií by neodpovídala); pak, stejně
     * jako seek, restart od začátku nad čistými kopiemi. */
    const st_REPLAY_CKPT *use = NULL;
    guint idx = 0;
    if (replay_ckpt_ring_find_step(&s_ckpt, step, g_media_writes, NULL, NULL, &idx) == REPLAY_CKPT_FOUND)
    {
        use = replay_ckpt_ring_get(&s_ckpt, idx);
        if (use->deviated) use = NULL;
        else replay_ckpt_ring_touch(&s_ckpt, idx);
    };
    if (!use && s_hist_on) return "no checkpoint of the history at or before the target";

    s_ckpt_load_quiet_screen = true;
    const char *e = NULL;
    if (use)
    {
        e = replay_ckpt_load(use, errbuf, errsize);
        if (!e) replay_play_restore_cursors(use);
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
        if (!e && use->dbg)
        {
            callstack_state_restore((const st_CALLSTACK_STATE *)use->dbg);
            if (out_callstack) *out_callstack = true;
        };
#endif
    }
    else
    {
        e = replay_play_restart(errbuf, errsize);
    };
    s_ckpt_load_quiet_screen = false;
    if (e)
    {
        replay_play_finish(REPLAY_OUTCOME_ERROR, e, NULL);
        return e;
    };
    if (!s_play) return "the playback ended";
    if (out_loaded_step) *out_loaded_step = g_mzarch_main.step_count;
    replay_publish();
    return NULL;
}


uint32_t replay_tt_axis_id(void)
{
    return s_hist_on ? s_hist_cur_id : 0;
}


bool replay_tt_position_valid(uint64_t step, uint32_t axis_id)
{
    if (!s_hist_on) return s_play && !s_deviated && axis_id == 0 && step >= s_start_step;
    if (axis_id == s_hist_cur_id)
    {
        replay_hist_extend_end();
        const uint64_t end = s_hist_past ? s_hist_end_step : g_mzarch_main.step_count;
        return step >= replay_hist_axis_begin(s_hist_axes ? s_hist_cur : 0) && step <= end;
    };
    for (guint i = 0; s_hist_axes && i < s_hist_axes->len; i++)
    {
        if (i == s_hist_cur) continue;
        const st_REPLAY_HIST_AXIS *a = (const st_REPLAY_HIST_AXIS *)g_ptr_array_index(s_hist_axes, i);
        if (a->id == axis_id) return step >= replay_hist_axis_begin(i) && step <= a->end_step;
    };
    return false;
}


#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
/**
 * @brief Načte počáteční checkpoint aktuální osy (přechod vpřed přes měkkou hranici).
 * @return NULL = hotovo, jinak chyba.
 */
static const char *replay_hist_load_begin(char *errbuf, size_t errsize)
{
    if (!s_ckpt.count) return "the history axis has no checkpoint";
    const st_REPLAY_CKPT *use = replay_ckpt_ring_get(&s_ckpt, 0);
    replay_ckpt_ring_touch(&s_ckpt, 0);
    const char *e = replay_ckpt_load(use, errbuf, errsize);
    if (e) return e;
    replay_play_restore_cursors(use);
    if (use->dbg) callstack_state_restore((const st_CALLSTACK_STATE *)use->dbg);
    else callstack_mark_partial();
    debugger_reset_history();
    stack_history_reset();
    return NULL;
}


/**
 * @brief Stroj stojí v bodě odložení sítě karty (minulost nejnovější osy): vrátí živý stav.
 *
 * Osa zůstane v poloze past, do přítomnosti ji přepne nejbližší bod B_f
 * (replay_on_frame_boundary()); modul mezitím volá už skutečné sokety.
 * @return true = živý stav vrácen.
 */
static bool replay_hist_net_at_park_point(void)
{
    if (!s_hist_on || !s_hist_past || !replay_hist_net_can_keep(true)) return false;
    unicard_net_host_hist_unpark(1);
    return true;
}


/**
 * @brief Po zastavení, které nastavil rozběh (replay_hist_before_resume()), pokračuje v běhu.
 *
 * Bez záznamu zastavení (K3), dočasný breakpoint (Step Over, Run to
 * Cursor) platí dál.
 * @return true (emulace znovu běží).
 */
static bool replay_hist_resume_after_stop(void)
{
    if (s_hist_saved_tmp_bp >= 0) bptmap_set_temporary_event((uint16_t)s_hist_saved_tmp_bp);
    s_hist_saved_tmp_bp = -1;
    replay_hist_before_resume(false);
    g_emulator.pause_reason = EMU_PAUSE_REASON_NONE;
    emulator_pause(false);
    return true;
}


bool replay_hist_on_pause(void)
{
    const bool armed = s_hist_end_armed;
    s_hist_end_armed = false;
    if (armed) run_control_stop_at_clear();
    if (!s_hist_on || !s_hist_past) return false;
    if (timetravel_busy()) return false;
    if (replay_hist_cur_is_newest())
    {
        /* Bod odložení sítě karty: dál skutečné sokety. */
        if (!replay_hist_net_at_park_point() || !armed) return false;
        return replay_hist_resume_after_stop();
    };
    if (g_mzarch_main.step_count != s_hist_end_step) return false;

    /* Konec starší osy: stav "před zásahem" na hranici se nezobrazuje,
     * stroj přejde na začátek novější osy (stav po zásahu); osy bez délky
     * přejde všechny. */
    char errbuf[160];
    do
    {
        replay_hist_switch(s_hist_cur + 1);
        s_ckpt_load_quiet_screen = false;
        const char *e = replay_hist_load_begin(errbuf, sizeof(errbuf));
        if (e)
        {
            fprintf(stderr, "[REPLAY] history: crossing to the newer axis failed: %s\n", e);
            replay_hist_stop("error");
            return false;
        };
        s_hist_crossings++;
    } while (s_hist_cur + 1 < s_hist_axes->len && g_mzarch_main.step_count == s_hist_end_step);
    replay_publish();
    if (!armed) return false;
    return replay_hist_resume_after_stop();
}


void replay_hist_before_resume(bool step_call)
{
    if (!s_hist_on || !s_hist_past || timetravel_busy()) return;
    uint64_t stop = s_hist_end_step;
    if (replay_hist_cur_is_newest())
    {
        /* Síť karty: rozběh z bodu odložení pokračuje se skutečnými sokety,
         * před ním zastaví v bodě odložení (replay_hist_on_pause()). */
        if (replay_hist_net_at_park_point()) return;
        if (!unicard_net_host_hist_parked() || s_net_park_lost) return;
        stop = s_net_park_step;
    };
    if (step_call) return;
    /* slot zastavení drží jiný příkaz (run_until_ticks, goto): běh přejede
     * hranici po starší ose (novější osy pak zahodí replay_hist_go_live()),
     * bod odložení sítě karty přejede (výpadek, pokud modul za ním vrstvu volal) */
    if (g_debugger.stop_at_active || g_debugger.stop_after_insn) return;
    if (g_mzarch_main.step_count >= stop) return;
    s_hist_saved_tmp_bp = g_bptmap.temporary_bpt_addr;
    run_control_stop_at_step_arm(stop, EMU_PAUSE_REASON_STEP_BACK);
    s_hist_end_armed = true;
}
#endif


bool replay_tt_take_short(void)
{
    if (!s_play || s_deviated || !s_ckpt.capacity) return false;
#ifndef NDEBUG
    /* ARCHITEKTURA oddíl 7: na hranici per-event blok nic nedluží */
    g_assert(mzarch_main_boundary_flags_idle());
#endif
    guint idx = 0;
    if (replay_ckpt_ring_find_step(&s_ckpt, g_mzarch_main.step_count, g_media_writes, NULL, NULL, &idx)
            != REPLAY_CKPT_NONE
        && replay_ckpt_ring_get(&s_ckpt, idx)->step == g_mzarch_main.step_count)
    {
        return false;
    };
    st_REPLAY_CKPT c;
    if (!replay_ckpt_capture(&c, REPLAY_CKPT_F_SHORT)) return false;
    bool kept = replay_ckpt_ring_insert(&s_ckpt, &c);
    replay_publish();
    return kept;
}


/* ================================================================
 * Goto přehrávání (čas v taktech GDG)
 * ================================================================ */

bool replay_goto_stop_out_of_range(void)
{
    if (s_goto_frame_check)
    {
        /* Cíl zadaný snímkem: délka cílového snímku je známá, až když
         * skončí. Zastavení v následujícím snímku je v pořádku jen jako
         * doběh k hranici instrukce z taktu, který ve snímku ještě ležel;
         * takt na konci snímku nebo za ním je mimo rozsah. Ve vzdálenějším
         * snímku skončí jen cíl za koncem snímku. */
        s_goto_frame_check = false;
        uint64_t screens = (uint64_t)g_gdg.total_elapsed.screens;
        if (screens == s_goto_frame + 1u)
        {
            uint64_t len = (uint64_t)gdg_compute_total_ticks(0u) - s_goto_frame_start;
            s_goto_out_of_range = ((uint64_t)s_goto_frame_ticks >= len);
        }
        else if (screens > s_goto_frame + 1u)
        {
            s_goto_out_of_range = true;
        };
    };
    return s_goto_out_of_range;
}


bool replay_goto_result_for_run(uint64_t run_seq, bool *out_of_range)
{
    if (!s_goto_run_seq || (s_goto_run_seq != run_seq)) return false;
    if (out_of_range) *out_of_range = replay_goto_stop_out_of_range();
    return true;
}


/**
 * @brief Konec goto: potlačení breakpointů pryč, rychlost jako před goto.
 *
 * Volá ho první průchod paused smyčkou po zastavení (cíl, breakpoint
 * s keep, konec nebo rozjetí přehrávání, uživatel) a konec přehrávání.
 * @post s_goto_active == false.
 */
static void replay_goto_finish(void)
{
    if (!s_goto_active) return;
    s_goto_active = false;
    (void)replay_goto_stop_out_of_range();
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    run_control_stop_at_clear();
    g_debugger.bp_suppress = 0;
#endif
    if (!s_goto_saved_max) emulator_max_speed(false);
    /* Hrající páska s cpu_boost si MAX SPEED drží sama. */
    cmt_cpu_boost_apply();
    replay_publish();
}


#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
/**
 * @brief Na hranici snímku seeku (nebo hned, bez seeku): zapnout zastavení
 *        na čase, případně checkpoint.
 *
 * @param paused true = emulace stojí v pauze (paused smyčka), false = běží
 *               (bod B_f dohrávání seeku).
 * @return true = je potřeba běžet (emulaci rozběhnout), false = cíl už
 *         dosažen (v pauze goto skončilo, za běhu se emulace zastaví).
 */
static bool replay_goto_arm(bool paused)
{
    bool at_boundary = paused ? replay_paused_at_boundary() : true;
    if (s_goto_ckpt && at_boundary && !s_goto_ckpt_taken)
    {
        size_t before = s_ckpt.count;
        bool had = replay_ckpt_ring_has_frame(&s_ckpt, replay_current_frame());
        replay_ckpt_take_ex(true);
        s_goto_ckpt_taken = had || s_ckpt.count != before
                            || replay_ckpt_ring_has_frame(&s_ckpt, replay_current_frame());
    };
    if (s_goto_by_frame)
    {
        /* Cíl zadaný snímkem: čas se určí až teď, ze skutečného začátku
         * snímku (délku předchozích snímků může zkrátit bit CKSW). Sem se
         * dojde na hranici cílového snímku; kdyby byl snímek už jiný
         * (nemá nastat), goto skončí v aktuálním bodě. */
        s_goto_by_frame = false;
        if ((uint64_t)g_gdg.total_elapsed.screens == s_goto_frame)
        {
            s_goto_frame_start = (uint64_t)gdg_compute_total_ticks(0u);
            s_goto_ticks = s_goto_frame_start + s_goto_frame_ticks;
            s_goto_frame_check = true;
        }
        else
        {
            s_goto_ticks = gdg_get_total_ticks();
        };
    };
    if (gdg_get_total_ticks() >= s_goto_ticks)
    {
        if (paused)
        {
            replay_goto_finish();
        }
        else
        {
            g_emulator.pause_reason = EMU_PAUSE_REASON_REPLAY_GOTO;
            emulator_pause(true);
        };
        return false;
    };
    run_control_stop_at_arm(s_goto_ticks, EMU_PAUSE_REASON_REPLAY_GOTO);
    if (!g_emulator.max_speed) emulator_max_speed(true);
    return true;
}
#endif


/**
 * @brief Goto při přehrávání (paused smyčka): seek na snímek cíle a dojetí.
 *
 * @param r       Požadavek (ticks, keep_bps, ckpt_at_target).
 * @param[out] out_run true = emulaci rozběhnout (seek nebo dojetí běží).
 * @return NULL = v pořádku, jinak chyba anglicky (stav beze změny, pokud
 *         chyba nevznikla až při načtení checkpointu).
 */
static const char *replay_play_goto(const st_REPLAY_REQ *r, bool *out_run, char *errbuf, size_t errsize)
{
    *out_run = false;
#ifndef MZ800EMU_CFG_DEBUGGER_ENABLED
    (void)r;
    (void)errbuf;
    (void)errsize;
    return "goto needs a build with the debugger";
#else
    /* Snímek cíle: odhad z absolutního času a jmenovité délky snímku.
     * Snímky zkrácené bitem CKSW (MZ-800) trvají méně, čas tedy odpovídá
     * vyššímu číslu snímku, než dá dělení: odhad je dolní mez (nejníž
     * snímek 0), seek skončí dřív a zbytek doběhne dojetí na čas. Odhad
     * zpřesní zaznamenané časy snímků z hashes.csv (řádek s časem <= cíl
     * dává dolní mez snímku). Bez CKSW je odhad přesný. */
    if (r->by_frame)
    {
        /* Cíl zadaný snímkem a takty od jeho začátku: seek na hranici
         * snímku, čas určí replay_goto_arm() ze skutečného začátku snímku. */
        if ((uint64_t)r->frames < s_start_screens) return "target frame is before the start of the replay";
        if (((uint64_t)r->frames == s_start_screens) && (r->frame_ticks < s_start_frame_ticks))
        {
            return "target time is before the start of the replay";
        };
        uint64_t rel = (uint64_t)r->frames - s_start_screens;
        if (rel >= s_play->frames) return "target frame is after the end of the replay";

        s_goto_saved_max = g_emulator.max_speed;
        s_goto_active = true;
        s_goto_by_frame = true;
        s_goto_frame_check = false;
        s_goto_out_of_range = false;
        s_goto_run_seq = run_log_current(NULL) + 1u;
        s_goto_frame = (uint64_t)r->frames;
        s_goto_frame_ticks = r->frame_ticks;
        s_goto_ticks = 0;
        s_goto_ckpt = r->ckpt_at_target;
        s_goto_ckpt_taken = false;
        s_goto_seek_from = REPLAY_GOTO_FROM_NONE;
        g_debugger.bp_suppress = r->keep_bps ? 0 : 1;

        if (((uint64_t)g_gdg.total_elapsed.screens == s_goto_frame)
            && (g_gdg.total_elapsed.ticks <= r->frame_ticks))
        {
            /* Cíl dopředu v běžícím snímku: stačí dojet. */
            *out_run = replay_goto_arm(true);
            replay_publish();
            return NULL;
        };
        bool frun = false;
        const char *fe = replay_play_seek_from((uint32_t)rel, &frun, &s_goto_seek_from, errbuf, errsize);
        if (fe || !s_play)
        {
            replay_goto_finish();
            return fe;
        };
        *out_run = frun ? true : replay_goto_arm(true);
        replay_publish();
        return NULL;
    };
    const uint64_t vst = (uint64_t)VIDEO_SCREEN_TICKS;
    if (r->ticks < s_start_ticks) return "target time is before the start of the replay";
    uint64_t f_abs = r->ticks / vst;
    uint64_t f = (f_abs > s_start_screens) ? (f_abs - s_start_screens) : 0;
    bool f_from_row = false;
    for (guint i = 0; i < s_play->hashes->len; i++)
    {
        const st_REPLAY_HASH_ROW *row = &g_array_index(s_play->hashes, st_REPLAY_HASH_ROW, i);
        if (row->ticks > r->ticks) break;
        if (row->frame > f)
        {
            f = row->frame;
            f_from_row = true;
        };
    };
    if (f >= s_play->frames) return "target time is after the end of the replay";
    uint32_t seek_f = (uint32_t)f;
    if (!f_from_row && ((r->ticks % vst) < REPLAY_GOTO_BOUNDARY_MARGIN) && seek_f > 0) seek_f--;

    s_goto_saved_max = g_emulator.max_speed;
    s_goto_active = true;
    s_goto_by_frame = false;
    s_goto_frame_check = false;
    s_goto_out_of_range = false;
    s_goto_run_seq = run_log_current(NULL) + 1u;
    s_goto_ticks = r->ticks;
    s_goto_ckpt = r->ckpt_at_target;
    s_goto_ckpt_taken = false;
    s_goto_seek_from = REPLAY_GOTO_FROM_NONE;
    g_debugger.bp_suppress = r->keep_bps ? 0 : 1;

    uint64_t now = gdg_get_total_ticks();
    if (r->ticks >= now && seek_f <= replay_current_frame())
    {
        /* Cíl dopředu v běžícím snímku: stačí dojet. */
        *out_run = replay_goto_arm(true);
        replay_publish();
        return NULL;
    };
    bool run = false;
    const char *e = replay_play_seek_from(seek_f, &run, &s_goto_seek_from, errbuf, errsize);
    if (e || !s_play)
    {
        replay_goto_finish();
        return e;
    };
    /* run: dohrávání na hranici seek_f běží, zastavení na čase zapne
     * replay_on_frame_boundary(); jinak stojí na hranici seek_f. */
    *out_run = run ? true : replay_goto_arm(true);
    replay_publish();
    return NULL;
#endif
}


/**
 * @brief Goto na ose historie (paused smyčka): dojetí na čas, dozadu přes checkpoint.
 *
 * Cíl je čas GDG v rozsahu od prvního checkpointu osy po její konec
 * (v poloze past `s_hist_end_ticks`, jinak aktuální čas). Cíl za aktuálním
 * časem (jen v poloze past) se dojede přehráním osy; cíl před ním načte
 * nejnovější checkpoint osy s časem <= cíl (osa přejde do polohy past),
 * vyprázdní historii instrukcí a zásobníku jako krok zpět a dojede. Na
 * konci osy goto zastaví s `at_end`, dál živě jde až Continue (stejně jako
 * po kroku zpět). Uživatelské breakpointy podle `keep_bps`.
 *
 * @param r            Požadavek (ticks, keep_bps); cíl snímkem se odmítne.
 * @param[out] out_run true = emulaci rozběhnout (dojetí běží).
 * @param errbuf       Buffer pro text chyby načtení checkpointu.
 * @param errsize      Velikost @p errbuf.
 * @return NULL = v pořádku, jinak chyba anglicky; odmítnutí před načtením
 *         checkpointu stav nemění.
 *
 * @pre Emulační vlákno, pauza, osa historie běží (`s_hist_on`).
 */
static const char *replay_hist_goto(const st_REPLAY_REQ *r, bool *out_run, char *errbuf, size_t errsize)
{
    *out_run = false;
#ifndef MZ800EMU_CFG_DEBUGGER_ENABLED
    (void)r;
    (void)errbuf;
    (void)errsize;
    return "goto needs a build with the debugger";
#else
    if (r->by_frame) return "on the step-back history goto takes a time in ticks, not a frame";
    if (!s_ckpt.count) return "the history has no checkpoint yet";
    const uint64_t now = gdg_get_total_ticks();
    const uint64_t end = s_hist_past ? s_hist_end_ticks : now;
    if (r->ticks < replay_ckpt_ring_get(&s_ckpt, 0)->ticks) return "target time is before the start of the history";
    if (r->ticks > end) return "target time is after the end of the history";

    /* Checkpoint pro cíl dozadu vybrat před změnou stavu: odmítnutí nic nemění.
     * Buffer je řazený podle kroku i času, poslední vyhovující je nejnovější. */
    guint idx = 0;
    bool found = false;
    if (r->ticks < now)
    {
        for (guint i = 0; i < s_ckpt.count; i++)
        {
            const st_REPLAY_CKPT *c = replay_ckpt_ring_get(&s_ckpt, i);
            if (c->ticks > r->ticks) break;
            if (!c->deviated)
            {
                idx = i;
                found = true;
            };
        };
        if (!found) return "no checkpoint of the history at or before the target";
    };

    s_goto_saved_max = g_emulator.max_speed;
    s_goto_active = true;
    s_goto_by_frame = false;
    s_goto_frame_check = false;
    s_goto_out_of_range = false;
    s_goto_run_seq = run_log_current(NULL) + 1u;
    s_goto_ticks = r->ticks;
    s_goto_ckpt = false;
    s_goto_ckpt_taken = false;
    s_goto_seek_from = REPLAY_GOTO_FROM_NONE;
    g_debugger.bp_suppress = r->keep_bps ? 0 : 1;

    if (found)
    {
        if (!s_hist_past) replay_hist_enter_past();
        const st_REPLAY_CKPT *use = replay_ckpt_ring_get(&s_ckpt, idx);
        replay_ckpt_ring_touch(&s_ckpt, idx);
        s_ckpt_load_quiet_screen = true;
        const char *e = replay_ckpt_load(use, errbuf, errsize);
        s_ckpt_load_quiet_screen = false;
        if (e)
        {
            replay_goto_finish();
            return e;
        };
        replay_play_restore_cursors(use);
        /* Jako krok zpět (timetravel_reset_tools()): historie instrukcí
         * a zásobníku patří k opuštěné budoucnosti. */
        debugger_reset_history();
        stack_history_reset();
        if (use->dbg) callstack_state_restore((const st_CALLSTACK_STATE *)use->dbg);
        else callstack_mark_partial();
    };
    *out_run = replay_goto_arm(true);
    replay_publish();
    return NULL;
#endif
}


/* ================================================================
 * Háčky emu vlákna
 * ================================================================ */

/** @brief Přehrávání: živý reset (replay_divert_reset_request()) = odchýlení. */
static void replay_play_check_live_reset(void)
{
    g_mutex_lock(&s_lock);
    bool live_reset = s_pending_reset;
    s_pending_reset = false;
    g_mutex_unlock(&s_lock);
    if (live_reset) replay_deviate("reset during playback");
}


/** @brief Pozastaví emulaci kvůli požadavku (vyřídí ho paused smyčka). */
static void replay_pause_for_request(void)
{
    if (EMULATOR_TEST_PAUSED) return;
    s_resume_after_request = true;
    g_emulator.pause_reason = EMU_PAUSE_REASON_REPLAY;
    emulator_pause(true);
}


void replay_on_frame_boundary(void)
{
    /* Režim historie: řez, start a konec osy; konec osy v poloze past
     * (první bod B_f za koncem) = dál živě. */
    replay_hist_service(true);
    if (s_hist_past && replay_current_frame() > s_play->frames) replay_hist_go_live();

    /* Vstupy a operace kazety z UI mimo záznam: provést hned na hranici
     * snímku, při přehrávání zahodit. */
    if (!s_rec && replay_ui_cmt_pending())
    {
        replay_ui_off_drain(!s_play);
        replay_ui_cmt_drain(REPLAY_AT_BOUNDARY);
    };
    if (s_rec)
    {
        s_frame = replay_current_frame();
        replay_rec_boundary();
        replay_ckpt_on_boundary();
        s_boundary_ticks = gdg_get_total_ticks();
        /* historie: prodlevy autotype čekají v cestě mimo záznam */
        if (s_hist_on && replay_ui_cmt_pending()) replay_hist_off_inputs();
        replay_publish();
    }
    else if (s_play)
    {
        replay_play_check_live_reset();
        s_frame = replay_current_frame();
        replay_play_step();
        if (s_play) replay_ckpt_on_boundary();
        s_boundary_ticks = gdg_get_total_ticks();
        if (s_play && s_seeking && s_frame >= s_seek_target)
        {
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
            if (s_goto_active)
            {
                /* Goto: místo pauzy seeku dojet na čas (MAX SPEED zůstane). */
                replay_seek_done(false);
                (void)replay_goto_arm(false);
            }
            else
#endif
            {
                replay_seek_done(true);
            };
            replay_publish();
        };
    };

    if (!replay_have_request()) return;

    /* Konec záznamu / přehrávání jde vyřídit hned na hranici; start
     * potřebuje pauzu (snapshot). */
    if ((s_rec || s_play) && !s_hist_on && replay_head_is_stop())
    {
        st_REPLAY_REQ *r = replay_dequeue();
        char errbuf[REPLAY_STATUS_TEXT_MAX];
        const char *e = NULL;
        if (s_rec) e = replay_rec_stop(true, errbuf, sizeof(errbuf));
        else replay_play_finish(REPLAY_OUTCOME_STOPPED, "stopped by request", NULL);
        replay_request_done(r->seq, e == NULL, e);
        replay_req_free(r);
        if (!replay_have_request()) return;
    };
    replay_pause_for_request();
}


void replay_on_drain_point(void)
{
    if (!s_play) return;
    replay_play_events_at(REPLAY_AT_DRAIN);
}


void replay_on_paused(void)
{
    /* Goto končí první pauzou (cíl, breakpoint s keep, konec přehrávání,
     * uživatel, další požadavek). */
    if (s_goto_active) replay_goto_finish();
    replay_hist_service(false);
    if (s_rec) replay_rec_paused();
    else if (s_play && !s_hist_on) replay_play_check_live_reset();
    if (s_hist_on && s_rec && replay_ui_cmt_pending()) replay_hist_off_inputs();
    /* Mimo záznam vstupy a operace kazety z UI hned, při přehrávání je zahodit. */
    if (!s_rec && replay_ui_cmt_pending())
    {
        replay_ui_off_drain(!s_play);
        replay_ui_cmt_drain(REPLAY_AT_PAUSE);
    };

    if (!replay_have_request()) return;

    bool stay_paused = false;
    bool start_running = false;
    st_REPLAY_REQ *r;
    while ((r = replay_dequeue()) != NULL)
    {
        char errbuf[REPLAY_STATUS_TEXT_MAX];
        const char *e = NULL;
        const char *note = NULL; /* poznámka k úspěšnému požadavku */
        /* Revize stavu (state_rev.h, Z8): každý vyřízený požadavek (start,
         * stop, rewind, seek, goto) může stav změnit; i odmítnutý (bezpečný
         * směr). */
        STATE_REV_BUMP(STATE_REV_SRC_REPLAY);
        switch (r->kind)
        {
            case REPLAY_REQ_RECORD:
                /* .mzr má přednost: osa historie skončí a začne po jeho konci */
                replay_hist_stop("mzr");
                if (s_rec || s_play) e = "recording or playback is already running";
                else e = replay_rec_start(r, errbuf, sizeof(errbuf));
                if (e)
                {
                    g_mutex_lock(&s_lock);
                    g_strlcpy(s_status.path, r->path ? r->path : "", sizeof(s_status.path));
                    g_mutex_unlock(&s_lock);
                    replay_publish_outcome(REPLAY_OUTCOME_ERROR, 0, e, NULL, NULL);
                    if (s_rec_must_save)
                    {
                        automation_request_exit(AUTOMATION_EXIT_ERROR, AUTOMATION_REASON_ERROR, e, NULL);
                    };
                }
                else note = errbuf;
                break;
            case REPLAY_REQ_PLAY:
                replay_hist_stop("mzr");
                if (s_rec || s_play) e = "recording or playback is already running";
                else e = replay_play_start(r, errbuf, sizeof(errbuf));
                if (e)
                {
                    replay_publish_outcome(REPLAY_OUTCOME_ERROR, 0, e, NULL, NULL);
                    if (s_exit_at_end)
                    {
                        automation_request_exit(AUTOMATION_EXIT_ERROR, AUTOMATION_REASON_ERROR, e, NULL);
                    };
                }
                else if (r->pause_after_load)
                {
                    stay_paused = true;
                }
                else
                {
                    /* Přehrávání se po načtení rozběhne i z pauzy,
                     * kterou nevyvolal požadavek. */
                    start_running = true;
                };
                break;
            case REPLAY_REQ_STOP:
                if (s_hist_on) e = "nothing to stop";
                else if (s_rec) e = replay_rec_stop(replay_paused_at_boundary(), errbuf, sizeof(errbuf));
                else if (s_play) replay_play_finish(REPLAY_OUTCOME_STOPPED, "stopped by request", NULL);
                else e = "nothing to stop";
                break;
            case REPLAY_REQ_REWIND:
            case REPLAY_REQ_SEEK:
            {
                bool run = false;
                if (s_hist_on) e = (r->kind == REPLAY_REQ_SEEK) ? "seek works only during playback"
                                                                : "nothing is recording or playing";
                else if (r->kind == REPLAY_REQ_REWIND && s_rec) e = replay_rec_rewind(r->frames, errbuf, sizeof(errbuf));
                else if (!s_play) e = (r->kind == REPLAY_REQ_SEEK) ? "seek works only during playback"
                                                                    : "nothing is recording or playing";
                else if (r->kind == REPLAY_REQ_REWIND) e = replay_play_rewind(r->frames, &run, errbuf, sizeof(errbuf));
                else e = replay_play_seek(r->frames, &run, errbuf, sizeof(errbuf));
                /* Úspěch: dohrávání seeku běží, jinak emulace zůstane stát
                 * na hranici snímku checkpointu. Odmítnutí stav nemění. */
                if (!e && run) start_running = true;
                else if (!e) stay_paused = true;
                break;
            };
            case REPLAY_REQ_GOTO:
            {
                bool run = false;
                if (s_hist_on) e = replay_hist_goto(r, &run, errbuf, sizeof(errbuf));
                else if (!s_play) e = "goto works only during playback or on the step-back history";
                else e = replay_play_goto(r, &run, errbuf, sizeof(errbuf));
                if (!e && run) start_running = true;
                else if (!e) stay_paused = true;
                break;
            };
        };
        replay_request_done(r->seq, e == NULL, e ? e : note);
        replay_req_free(r);
    };

    /* Přehrávání mohlo skončit hned při startu (rozjetí na snímku 0 nebo
     * záznam s nulovou délkou) - pak zůstat v pauze. */
    bool resume = start_running && s_play != NULL;
    if (s_resume_after_request)
    {
        s_resume_after_request = false;
        if (!stay_paused && g_emulator.pause_reason == EMU_PAUSE_REASON_REPLAY) resume = true;
    };
    if (resume && !stay_paused)
    {
        emulator_pause(false);
    };

    /* Žádost o konec běhu z tohoto průchodu (přehrávání skončilo nebo
     * selhalo hned při startu s --exit-at-replay-end): automatizace ji
     * jinak vyřizuje jen na vstupu do pauzy, a ta už proběhla. Bez
     * žádosti nedělá nic. */
    automation_on_paused();
}


bool replay_shutdown(void)
{
    if (s_rec)
    {
        char errbuf[REPLAY_STATUS_TEXT_MAX];
        /* Konec procesu z paused smyčky (automatizace, zavření okna) stojí
         * typicky na hranici snímku - pak i se závěrečným hashem. */
        (void)replay_rec_stop(replay_paused_at_boundary(), errbuf, sizeof(errbuf));
    };
    if (s_play)
    {
        replay_seek_done(false);
        replay_goto_finish();
        replay_data_free(s_play);
        s_play = NULL;
        replay_media_restore(); /* bez ochrany: proces končí, program už nic neprovede */
    };
    replay_ckpt_end();
    replay_joy_latch(false);
    replay_set_mode(REPLAY_MODE_OFF);
    g_mutex_lock(&s_lock);
    st_REPLAY_UI_CMT *u;
    while ((u = (st_REPLAY_UI_CMT *)g_queue_pop_head(&s_ui_cmt)) != NULL)
    {
        g_free(u->path);
        g_free(u);
    };
    replay_ui_off_clear_locked();
    g_atomic_int_and((guint *)&g_replay_frame_hook, ~(guint)REPLAY_HOOK_UI);
    g_mutex_unlock(&s_lock);
    st_REPLAY_REQ *r;
    while ((r = replay_dequeue()) != NULL)
    {
        replay_request_done(r->seq, false, "emulator is shutting down");
        replay_req_free(r);
    };
    return !s_rec_lost;
}


/* ================================================================
 * Vstupy z UI vlákna
 * ================================================================ */

void replay_host_keyboard_submit(const uint8_t *matrix, int joy_dev, uint8_t joy_state)
{
    int mode = g_atomic_int_get(&g_replay_mode);
    if (mode == REPLAY_MODE_PLAYING) return;
    /* Osa historie sbírá vstupy jako záznam; v poloze past se matice jen
     * uloží (přehrávání ji nepoužije, platí až po návratu do live). */
    if (mode == REPLAY_MODE_RECORDING || g_atomic_int_get(&s_hist_on_flag))
    {
        g_mutex_lock(&s_lock);
        memcpy(s_host_kbd, matrix, sizeof(s_host_kbd));
        s_host_joy_dev = joy_dev;
        s_host_joy_state = joy_state;
        g_mutex_unlock(&s_lock);
        return;
    };
    /* Mimo záznam matici zapíše emu vlákno (replay_ui_off_drain()) na
     * hranici snímku nebo v paused smyčce; platí poslední sken. */
    g_mutex_lock(&s_lock);
    memcpy(s_off_host_kbd, matrix, sizeof(s_off_host_kbd));
    s_off_host_joy_dev = joy_dev;
    s_off_host_joy_state = joy_state;
    s_off_host_pending = true;
    replay_ui_hook_refresh_locked();
    g_mutex_unlock(&s_lock);
}


void replay_host_vkbd_set(int col, int bit, bool pressed)
{
    if (col < 0 || col >= REPLAY_KBD_COLS || bit < 0 || bit > 7) return;
    int mode = g_atomic_int_get(&g_replay_mode);
    if (mode == REPLAY_MODE_PLAYING) return;
    if (mode == REPLAY_MODE_RECORDING || g_atomic_int_get(&s_hist_on_flag))
    {
        g_mutex_lock(&s_lock);
        if (pressed) s_ui_vkbd[col] &= (uint8_t)~(1u << bit);
        else s_ui_vkbd[col] |= (uint8_t)(1u << bit);
        g_mutex_unlock(&s_lock);
        return;
    };
    /* Mimo záznam matici změní emu vlákno (replay_ui_off_drain()); platí
     * poslední změna bitu. */
    const uint8_t m = (uint8_t)(1u << bit);
    g_mutex_lock(&s_lock);
    if (pressed)
    {
        s_off_vkbd_press[col] |= m;
        s_off_vkbd_release[col] &= (uint8_t)~m;
    }
    else
    {
        s_off_vkbd_release[col] |= m;
        s_off_vkbd_press[col] &= (uint8_t)~m;
    };
    replay_ui_hook_refresh_locked();
    g_mutex_unlock(&s_lock);
}


void replay_host_autotype(const char *text, double kd_ms, double ku_ms)
{
    int mode = g_atomic_int_get(&g_replay_mode);
    if (mode == REPLAY_MODE_PLAYING) return;
    /* Při záznamu ho převezme bod B_f (zapíše ho), mimo záznam
     * replay_ui_off_drain(); emu vlákno vždy dostane vlastní kopii textu. */
    g_mutex_lock(&s_lock);
    g_free(s_pending_autotype_text);
    s_pending_autotype_text = g_strdup(text ? text : "");
    s_pending_kd_ms = (uint32_t)kd_ms;
    s_pending_ku_ms = (uint32_t)ku_ms;
    s_pending_autotype = true;
    replay_ui_hook_refresh_locked();
    g_mutex_unlock(&s_lock);
}


void replay_host_autotype_delays(double kd_ms, double ku_ms)
{
    if (g_atomic_int_get(&g_replay_mode) != REPLAY_MODE_OFF) return;
    g_mutex_lock(&s_lock);
    s_pending_delay_kd_ms = (uint32_t)kd_ms;
    s_pending_delay_ku_ms = (uint32_t)ku_ms;
    s_pending_delays = true;
    replay_ui_hook_refresh_locked();
    g_mutex_unlock(&s_lock);
}


/**
 * @brief Zařadí operaci kazety z UI (společné tělo replay_host_cmt() a replay_host_cmt_guarded()).
 * @param op Operace. @param arg Hodnota. @param path Cesta (zkopíruje se) nebo NULL.
 * @param guard Podmínky (zkopírují se), NULL = bez podmínek.
 */
static void replay_host_cmt_submit(en_REPLAY_CMT_OP op, int32_t arg, const char *path, const st_REPLAY_CMT_GUARD *guard)
{
    if (op < 0 || op >= REPLAY_CMT_OP_COUNT) return;
    if (g_atomic_int_get(&g_replay_mode) == REPLAY_MODE_PLAYING) return;
    st_REPLAY_UI_CMT *u = g_new0(st_REPLAY_UI_CMT, 1);
    u->op = op;
    u->arg = arg;
    u->path = g_strdup(path);
    if (guard) u->guard = *guard;
    g_mutex_lock(&s_lock);
    g_queue_push_tail(&s_ui_cmt, u);
    g_atomic_int_or((guint *)&g_replay_frame_hook, REPLAY_HOOK_UI);
    g_mutex_unlock(&s_lock);
}


void replay_host_cmt(en_REPLAY_CMT_OP op, int32_t arg, const char *path)
{
    replay_host_cmt_submit(op, arg, path, NULL);
}


void replay_host_cmt_guarded(en_REPLAY_CMT_OP op, int32_t arg, const st_REPLAY_CMT_GUARD *guard)
{
    replay_host_cmt_submit(op, arg, NULL, guard);
}


void replay_cmthack_note(const char *chosen)
{
    /* Osa historie soubor nedrží (bez kopií médií): výběr CMT hacku je řez. */
    if (s_hist_on)
    {
        replay_hist_note_cut("device_changed");
        return;
    };
    if (!s_rec) return;
    st_REPLAY_EVENT ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = REPLAY_EV_CMTHACK;
    ev.arg = -1;
    char *base = chosen ? g_path_get_basename(chosen) : g_strdup("");
    ev.text = base;
    if (chosen)
    {
        gchar *data = NULL;
        gsize len = 0;
        if (g_file_get_contents(chosen, &data, &len, NULL))
        {
            char slot[32];
            g_snprintf(slot, sizeof(slot), "cmthack.%d", s_cmthack_count);
            if (replay_data_add_media(s_rec, slot, chosen, (const uint8_t *)data, len, NULL, true) >= 0)
            {
                ev.arg = s_cmthack_count++;
            };
            g_free(data);
        };
        if (ev.arg < 0) replay_data_add_warning(s_rec, "cannot read a file chosen for the CMT hack");
    };
    replay_rec_log(&ev, REPLAY_AT_BOUNDARY);
    g_free(base);
}


bool replay_cmthack_playback(char **out_path)
{
    *out_path = NULL;
    if (!s_play) return false;
    while (s_cmthack_cursor < s_play->events->len)
    {
        const st_REPLAY_EVENT *ev = &g_array_index(s_play->events, st_REPLAY_EVENT, s_cmthack_cursor++);
        if (ev->kind != REPLAY_EV_CMTHACK) continue;
        if (ev->arg < 0) return true; /* v záznamu zrušeno */
        char slot[32];
        g_snprintf(slot, sizeof(slot), "cmthack.%d", ev->arg);
        const st_REPLAY_MEDIA *m = replay_data_find_media(s_play, slot);
        char *tmp = (m && m->data) ? replay_media_tmp_file(ev->text && ev->text[0] ? ev->text : "cmthack.mzf") : NULL;
        if (tmp && g_file_set_contents(tmp, (const gchar *)m->data, (gssize)m->size, NULL))
        {
            *out_path = tmp;
            return true;
        };
        g_free(tmp);
        replay_deviate("a CMT hack file of the replay is missing");
        return true;
    };
    replay_deviate("the CMT hack asked for more files than the replay has");
    return true;
}


bool replay_divert_reset_request(void)
{
    int mode = g_atomic_int_get(&g_replay_mode);
    /* Osa historie za běhu: reset jako událost v bodě B_f (v poloze past
     * napřed zkrácení a dál živě). V pauze se provede hned jako bez osy
     * a osu přeruší řez (replay_hist_on_reset()). Řezem jde i reset, který
     * ruší ochranu médií po přehrávání: znovu provedený úsek před ním by
     * jinak psal na disky, které byly v živém běhu chráněné. */
    if (mode == REPLAY_MODE_RECORDING
        || (g_atomic_int_get(&s_hist_on_flag) && !EMULATOR_TEST_PAUSED && !replay_media_protect_is_on()))
    {
        g_mutex_lock(&s_lock);
        s_pending_reset = true;
        g_mutex_unlock(&s_lock);
        return true;
    };
    if (mode == REPLAY_MODE_PLAYING)
    {
        /* Odchýlení zapíše emu vlákno (stav přehrávání patří jemu):
         * reset se provede jako dřív a přehrávač ho uvidí jako zásah. */
        g_mutex_lock(&s_lock);
        s_pending_reset = true;
        g_mutex_unlock(&s_lock);
    };
    return false;
}


/* ================================================================
 * Brána příkazů debuggeru
 * ================================================================ */

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

/** @brief Zapíše text odmítnutí (pod zámkem) a na stderr. */
static void replay_refuse(const char *fmt, const char *name)
{
    g_mutex_lock(&s_lock);
    g_snprintf(s_refusal, sizeof(s_refusal), fmt, name);
    fprintf(stderr, "[REPLAY] refused: %s\n", s_refusal);
    g_mutex_unlock(&s_lock);
}


/**
 * @brief Je příkaz zápisem volby sítě karty (settings_set `[UNICARD] net_cable`,
 *        `net_profile`, `net_allow`, `net_deny`)?
 *
 * Kabel a pravidla sítě karty smí za záznamu vstupů měnit i debugger: modul
 * změnu uvidí jen jako fakty (LINK, odmítnutí, ukončené spojení) a ty záznam
 * zapíše (událost `unicard_net`); přehrávání politiku nepoužívá.
 * @param rq Požadavek. @param cmd Příkaz bez příznaků.
 * @return true = settings_set na některou z těchto voleb.
 */
static bool replay_dbg_is_net_cable(const struct st_DBGAPI_CMDRQ *rq, en_DBGAPI_CMD cmd)
{
    if (cmd != DBGAPI_CMD_SETTINGS_SET) return false;
    const st_DBGAPI_SETTINGS_PARAM *p = (const st_DBGAPI_SETTINGS_PARAM *)rq->data_ptr;
    if (!p || !p->module || !p->element || strcmp(p->module, "UNICARD") != 0) return false;
    return strcmp(p->element, "net_cable") == 0 || strcmp(p->element, "net_profile") == 0
        || strcmp(p->element, "net_allow") == 0 || strcmp(p->element, "net_deny") == 0;
}


/**
 * @brief Mění příkaz vložené médium nebo připojené zařízení?
 *
 * Při přehrávání by vyměnil dočasnou kopii obrazu ze záznamu a konec přehrávání
 * by pak volbu uživatele zahodil (replay_media_restore()).
 */
static bool replay_dbg_changes_media(en_DBGAPI_CMD cmd)
{
    return cmd == DBGAPI_CMD_MEDIA_INSERT || cmd == DBGAPI_CMD_MEDIA_EJECT
        || cmd == DBGAPI_CMD_PERIPH_ATTACH || cmd == DBGAPI_CMD_PERIPH_DETACH;
}


bool replay_dbg_before(struct st_DBGAPI_CMDRQ *rq)
{
    s_hist_dbg_cut = NULL;
    if (s_applying) return true;
    en_DBGAPI_CMD cmd = (en_DBGAPI_CMD)(rq->cmd & DBGAPI_CMD_MASK);
    en_REPLAY_DBG_CLASS cls = replay_dbg_classify(cmd);
    if (s_hist_on)
    {
        /* Kabel a pravidla sítě karty osa zachytí jako fakty (bez řezu);
         * v poloze past napřed zkrátit osu a dál živě. */
        if (replay_dbg_is_net_cable(rq, cmd))
        {
            replay_hist_live_from_here();
            return true;
        };
        /* Osa historie nic neodmítá. Co přehrát nejde (FORBIDDEN, zásah
         * v pauze mimo hranici snímku), osu po provedení přeruší; zásah
         * v poloze past, který jde zaznamenat, napřed zkrátí osu a dál živě. */
        if (cls == REPLAY_DBG_ALLOW) return true;
        bool here = !EMULATOR_TEST_PAUSED || replay_paused_at_boundary();
        if (cls == REPLAY_DBG_FORBIDDEN) s_hist_dbg_cut = replay_hist_forbidden_reason(cmd);
        else if (!here)
        {
            s_hist_dbg_cut = "state_changed";
            /* Stisk a uvolnění v minulosti musí měnit klávesy držené z MCP,
             * ne matici vymazanou přehráváním; osa přejde do live až řezem. */
            if (s_hist_past && cls == REPLAY_DBG_INPUT) replay_hist_vkbd_restore();
        }
        else if (s_hist_past)
        {
            replay_hist_note_drop("truncated");
            replay_hist_go_live();
        };
        return true;
    };
    if (s_play && replay_dbg_changes_media(cmd))
    {
        replay_refuse("command %s is not allowed while a replay is played", dbgapi_cmd_to_str(cmd));
        return false;
    };
    if (!s_rec) return true;
    if (cls == REPLAY_DBG_FORBIDDEN && !replay_dbg_is_net_cable(rq, cmd))
    {
        replay_refuse("command %s is not allowed while recording a replay", dbgapi_cmd_to_str(cmd));
        return false;
    };
    if ((cls == REPLAY_DBG_RECORD || cls == REPLAY_DBG_INPUT) && EMULATOR_TEST_PAUSED && !replay_paused_at_boundary())
    {
        replay_refuse("command %s changes the machine in a pause between frame boundaries; "
                      "while recording, pause at a frame boundary (run with a frame count or deadline)",
                      dbgapi_cmd_to_str(cmd));
        return false;
    };
    return true;
}


void replay_dbg_after(struct st_DBGAPI_CMDRQ *rq, bool was_paused)
{
    if (s_applying) return;
    en_DBGAPI_CMD cmd = (en_DBGAPI_CMD)(rq->cmd & DBGAPI_CMD_MASK);
    en_REPLAY_DBG_CLASS cls = replay_dbg_classify(cmd);

    if (s_hist_dbg_cut)
    {
        const char *why = s_hist_dbg_cut;
        s_hist_dbg_cut = NULL;
        if (rq->success) replay_hist_note_cut(why);
        else if (s_hist_past && cls == REPLAY_DBG_INPUT)
        {
            /* příkaz selhal, osa zůstává v minulosti: držené klávesy zpět do úschovy */
            memcpy(s_hist_vkbd, g_pio8255.vkbd_matrix, sizeof(s_hist_vkbd));
            memset(g_pio8255.vkbd_matrix, 0xFF, sizeof(g_pio8255.vkbd_matrix));
        };
        return;
    };

    if (s_rec)
    {
        int cmt_op = -1;
        int32_t cmt_arg = 0;
        const char *cmt_path = NULL;
        if (cls == REPLAY_DBG_RECORD && rq->success
            && replay_dbg_cmt_op(cmd, rq->data_ptr, &cmt_op, &cmt_arg, &cmt_path))
        {
            /* Kazeta z MCP: událost `cmt` (přehraje ji i build bez
             * debuggeru), ne `dbg`. Operace už proběhla v dispatch. */
            st_REPLAY_EVENT ev;
            memset(&ev, 0, sizeof(ev));
            ev.kind = REPLAY_EV_CMT;
            ev.cmd = (char *)replay_cmt_op_name((en_REPLAY_CMT_OP)cmt_op);
            ev.arg = cmt_arg;
            ev.text = (char *)cmt_path;
            replay_rec_log(&ev, was_paused ? REPLAY_AT_PAUSE : REPLAY_AT_DRAIN);
            /* seek s pozicí v bloku (MCP position_ms): druhá událost `position` */
            if (replay_dbg_cmt_op_next(cmd, rq->data_ptr, &cmt_op, &cmt_arg))
            {
                ev.cmd = (char *)replay_cmt_op_name((en_REPLAY_CMT_OP)cmt_op);
                ev.arg = cmt_arg;
                ev.text = NULL;
                replay_rec_log(&ev, was_paused ? REPLAY_AT_PAUSE : REPLAY_AT_DRAIN);
            };
            replay_publish();
            return;
        };
        if (cls == REPLAY_DBG_RECORD && rq->success)
        {
            char *args = replay_dbg_args_to_json(cmd, rq->data_ptr);
            if (!args)
            {
                replay_note_external_write(dbgapi_cmd_to_str(cmd));
                return;
            };
            st_REPLAY_EVENT ev;
            memset(&ev, 0, sizeof(ev));
            ev.kind = REPLAY_EV_DBG;
            ev.cmd = (char *)replay_dbg_cmd_name(cmd);
            ev.args_json = args;
            replay_rec_log(&ev, was_paused ? REPLAY_AT_PAUSE : REPLAY_AT_DRAIN);
            g_free(args);
            replay_publish();
        }
        else if (cls == REPLAY_DBG_INPUT && was_paused)
        {
            replay_rec_sample(REPLAY_AT_PAUSE, false);
        };
        return;
    };

    if (s_play && rq->success && (cls == REPLAY_DBG_RECORD || cls == REPLAY_DBG_FORBIDDEN))
    {
        char *w = g_strdup_printf("%s during playback", dbgapi_cmd_to_str(cmd));
        replay_deviate(w);
        g_free(w);
    };
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
