#ifndef MZARCH_H
#define MZARCH_H

#include "main.h"

#include <stdint.h>
#include <stdbool.h>
#include <glib.h>
#include "app/app_thread.h"

#include "mzarch_config.h"
#include "libs/cpu-z80/z80.h"
#include "hw-generic/gdg/gdg.h"
#include "mzarch/mzevent.h"
#include "hw-generic/cursor556/cursor556.h"
#include "mzarch/bootstrap_device.h"

/**
 * @brief Poloha zadního přepínače SW1 MZ-800 (volba MZ-700 / MZ-800 módu).
 *
 * Hodnota je přímo bit 1 Status registru GDG (IN 0CEh). ROM 9Z-504M při
 * bitu 1 = 0 ponechá MZ-700 mód, při bitu 1 = 1 zapíše DMD = 0 (MZ-800
 * mód) a zhasne paletu - viz ]GOPGM (0ECFCh) a CTRL při resetu (0E853h).
 * Shodně T1-1 ("Stav přepínače MZ-700 ON ... ON = 0"). Poloha přepínače
 * nemění mód sama, čte ji jen ROM (a program).
 *
 * Číselné hodnoty jsou kompatibilní s elementem switch700 ve snapshotu.
 */
typedef enum en_MZ800_MODE_SW
{
    MZ800_MODE_SW_MZ700 = 0, /**< SW1 = ON: MZ-700 mód (výchozí, v praxi obvyklé nastavení) */
    MZ800_MODE_SW_MZ800 = 1, /**< SW1 = OFF: MZ-800 mód */
} en_MZ800_MODE_SW;

typedef enum en_MZ800_HWCOMPAT_ALLOW_PSG1
{
    MZ800_HWCOMPAT_ALLOW_PSG1_NO = 0,
    MZ800_HWCOMPAT_ALLOW_PSG1_YES,
} en_MZ800_HWCOMPAT_ALLOW_PSG1;

typedef struct st_mzarch_main
{
    z80_t *cpu; /* Model cpu-z80 */

    /** Oscilátor blikání kurzoru (556): výstup na PC6, nulování z PA7. Viz cursor556.h. */
    st_CURSOR556 cursor556;
    /**
     * Dřívější časovač kurzoru: počet snímků od posledního zápisu PA7 = 0.
     * Chování stroje už neřídí. Vede se jen proto, že je součástí otisku
     * stavu (prvek cursor_timer ve snapshotu): otisky v záznamech vstupů
     * pořízených staršími verzemi by jinak nesouhlasily.
     */
    unsigned cursor_timer;

    uint16_t instruction_addr; /* posledni adresa na ktere se nabirala instrukce */

    int instruction_tstates;             /* citac tstates vykonanych v instrukcnim cyklu */
    int instruction_insideop_sync_ticks; /* citac GDG ticks vykonanych v instrukcnim cyklu, ktere uz jsme v ramci sync vykonali */

    /* trace-suite: akumulator extra WAIT T-states pridanych behem aktualne
     * vykonavane instrukce (z volani z80_add_wait_states uvnitr insideop
     * sync paths). Cputrack hook tuto hodnotu po dokonceni instrukce precte
     * jako wait_extra_tstates a vynuluje spolu s instruction_tstates.
     * Saturace na 0xFFFFFFFF pri preteceni (~20 min HALT pri 3.5 MHz). */
    uint32_t instruction_wait_tstates;

    uint8_t regDBUS_latch; /* Obsahuje esoterickeho ducha hodnoty posledniho bajtu, ktery byl precten na datove sbernici */

    int pio8255_ct53g7; /* rizeni CTC0 v rezimu MZ700 */

    st_EMUEVENT event;

    unsigned interrupt;

    /**
     * Čas (gdg_get_total_ticks()), kdy linka INT (interrupt) naposledy přešla
     * z klidu do žádosti. Nastavuje mzarch_interrupt_manager(); čte
     * mzarch_main_process_interrupt() kvůli předstihu žádosti před koncem
     * instrukce (MZARCH_INTERRUPT_SETUP_TICKS). Ukládá se do snapshotu;
     * po resetu a po načtení staršího snapshotu je 0, tedy žádost dávno
     * platná.
     */
    uint64_t interrupt_rise_total_ticks;

    /**
     * Čas (gdg_get_total_ticks()), kdy zanikla žádost o přerušení od CTC2;
     * platí jen při interrupt_fall_check. Nastavuje mzarch_interrupt_manager().
     */
    uint64_t interrupt_fall_total_ticks;

    /**
     * Žádost od CTC2 zanikla a na konci této instrukce je třeba posoudit,
     * zda ji procesor ještě navzorkoval. Nastavuje mzarch_interrupt_manager(),
     * ruší mzarch_main_process_interrupt() na konci téže instrukce, takže
     * na hranici instrukcí je false a do snapshotu nepatří.
     */
    bool interrupt_fall_check;

    /**
     * Číslo kroku: počet průchodů hlavní smyčkou s provedeným z80_step()
     * (instrukce, iterace blokové instrukce, 4 T v HALT; případné přijetí
     * přerušení v témže průchodu je součástí kroku). Hranice před krokem k
     * má číslo k. Přičítá se bezpodmínečně ve všech buildech hned za
     * z80_step(), jinde se nemění; reset stroje ho nenuluje. Je ve snapshotu
     * (komponenta mzarch, mimo hashovací režim), starší snapshot = 0.
     * Adresa hranice pro krokování zpět (timetravel.h).
     */
    uint64_t step_count;

    /**
     * Počet přijatých přerušení (INT i NMI) od startu emulátoru; přičítá ho
     * mzarch_main_process_interrupt() při přijetí. Rozdíl mezi dvěma
     * hranicemi říká, zda krok obsahoval přijetí. Ve snapshotu jako
     * step_count (mimo hashovací režim), starší snapshot = 0.
     */
    uint32_t int_ack_count;

#if MZARCH == 800 /* HW experimenty pro MY-800 */
    en_MZ800_HWCOMPAT_ALLOW_PSG1 mz800_hwcompat_allow_psg1;

    /** Příznak M1 právě obsluhovaného čtení paměti (nenulový = instrukční
     *  výběr). Nastavuje ho memory_read_cb před čtením; model WAIT u VRAM
     *  podle něj určí T1r (M1 má 4 T, ostatní čtení 3 T). */
    int mreq_m1;
#endif /* MZARCH == 800 */

#if MZARCH != 700
    en_MZ800_MODE_SW mode_sw; /**< Poloha zadního přepínače SW1 (= bit 1 Status registru GDG) */
#endif /* MZARCH != 700 */

    app_mutex_t *reset_request_mutex;
    bool reset_request;         /**< Čeká reset stroje; čte a mění se jen pod reset_request_mutex. */
    /** Nápověda pro hlavní smyčku, že reset_request může být true (0 / 1,
     *  atomicky přes g_atomic_int_*). Nastavuje se pod reset_request_mutex
     *  spolu s reset_request a nuluje se s ním. Hlavní smyčka ji čte bez
     *  zámku před každou instrukcí a mutex zamyká jen při nenulové hodnotě,
     *  takže běžná instrukce zámek nestojí. Invariant: reset_request == true
     *  implikuje reset_request_hint == 1 (opačně platit nemusí). */
    gint reset_request_hint;
    unsigned reset_count;       /**< Inkrementuje se při každém dokončeném resetu. UI vlákno detekuje reset přes porovnání s předchozí hodnotou - umožňuje sync focus_addr na nové PC i při resetu z paused stavu (= bez normálního pause→run→pause přechodu). */

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* D.4 - SP threshold BP polling. Drží předchozí hodnotu SP pro edge
     * detekci crossing přes threshold. Inicializuje se při resetu na
     * aktuální cpu->sp (= žádný falešný edge po resetu). Aktualizuje se
     * v hot loop pouze pokud per_type_active[BPTMAP_IDX_SP_THRESHOLD]. */
    uint16_t bp_sp_prev;
#endif
} st_mzarch_main;

extern struct st_mzarch_main g_mzarch_main;

#if MZARCH != 700
/** @brief Nenulové, je-li zadní přepínač SW1 v poloze MZ-800 mód. */
#define MZARCH_TEST_MODE_SW_MZ800 (g_mzarch_main.mode_sw == MZ800_MODE_SW_MZ800)
#else
#define MZARCH_TEST_MODE_SW_MZ800 (0) /* MZ-700 nativní: přepínač MZ-700 / MZ-800 neexistuje */
#endif

typedef enum en_INSIDEOP
{
    // IORQ, MREQ a MREQ_E00x se od sebe nicim nelisi - jsou vsak rozdeleny jen pro lepsi debugovani
    INSIDEOP_IORQ = 0,  /* operace PREAD, PWRITE */
    INSIDEOP_MREQ,      /* obecna operace MREQ */
    INSIDEOP_MREQ_E00x, /* MREQ pro mapovane porty */
    // Synchronizace MZ700 VRAM MREQ pri neaktivnim VBLN
    INSIDEOP_MREQ_MZ700_VRAMCTRL,        /* MZ700 VRAM MREQ */
    INSIDEOP_MREQ_MZ800_VRAMCTRL_READ,   /* MZ-800 build: cteni VRAM pres GDG (model WAIT mz800_vramwait.h, rezim MZ-800 i MZ-700) */
    INSIDEOP_MREQ_MZ800_VRAMCTRL_WRITE,  /* MZ-800 build: zapis do VRAM pres GDG (model WAIT mz800_vramwait.h, rezim MZ-800 i MZ-700) */
    INSIDEOP_IORQ_PSG_WRITE,             /* IORQ wite byte do PSG */
    INSIDEOP_IORQ_GDG_WRITE,             /* MZ-800 build: IORQ zapis na porty GDG 0CCh az 0CFh (WAIT, dokud je nevyrizeny zapis do VRAM) */
} en_INSIDEOP;

#ifdef __cplusplus
extern "C"
{
#endif

    extern void mzarch_main_init(void);
    extern void mzarch_main(void);

    /**
     * @brief Resetuje stroj a zavede MZF stejně jako CLI `--run-mzf`.
     *
     * Provede úplný reset (mzarch_main_reset(): GDG, paměť, CPU, periferie,
     * stav debuggeru) a hned za ním mzarch_bootstrap_run_mzf(). Výsledný stav
     * nezávisí na tom, co v emulátoru běželo předtím, a je shodný se stavem
     * po startu emulátoru s `--run-mzf`.
     *
     * @param filename Cesta k MZF souboru (UTF-8).
     * @param device   Kód zařízení v BC jen pro toto spuštění, NULL =
     *                 nastavení `[CMT] run_mzf_device` (viz
     *                 mzarch_bootstrap_run_mzf()).
     *
     * @pre Volá se z emulátorového vlákna v bodě mezi instrukcemi (drain
     *      fronty dbgapi). Soubor ověřil volající: při nečitelném souboru
     *      se chová jako mzarch_bootstrap_run_mzf() (viz bootstrap.h).
     * @post PC = exec adresa MZF, BC = kód zařízení, CPU stojí před první
     *       instrukcí programu. Stav pauzy emulace se nemění.
     *
     * Vedlejší efekty: stejné jako tlačítko Reset (BP událost reset, záznam
     * COLD_RESET do Event Vieweru, zrušení frame-bounded běhu) plus zápisy
     * bootstrapu do periferií a RAM.
     */
    extern void mzarch_main_reset_and_run_mzf(const char *filename, const st_BOOTDEV_CHOICE *device);

    /**
     * @brief Okamžitý reset stroje (stejný jako tlačítko Reset, bez fronty žádostí).
     *
     * Volá ho záznam vstupů (replay.c), aby reset proběhl přesně v bodě
     * hranice snímku, kde ho záznam uložil, a ne až v příští iteraci
     * hlavní smyčky jako mzarch_platform_fn_reset_request().
     *
     * @pre Emulátorové vlákno, bod mezi instrukcemi (per-event blok nebo
     *      paused smyčka).
     * @post Stav jako po mzarch_main_reset(); stav pauzy se nemění.
     */
    extern void mzarch_main_reset_now(void);

    /**
     * @brief Reset stroje vyvolaný emulovaným hardwarem (signál /RESET z periferie).
     *
     * Pro periferie, které na skutečném stroji samy stáhnou /RESET (karta
     * Unicard: BOOT, GDGSYNC). Nastaví stejný příznak jako žádost z UI, ale
     * mimo záznam vstupů (nevolá replay_divert_reset_request()): reset je
     * důsledek emulace, při přehrání záznamu ho vyvolá tatáž instrukce
     * a hlavní smyčka ho provede na začátku další instrukce, tedy ve stejném
     * bodě jako při záznamu. Do souboru záznamu se nezapisuje.
     *
     * Bez inicializované platformy (mutex žádosti ještě neexistuje) nedělá nic.
     * @pre Emulátorové vlákno (obsluha portu uvnitř instrukce).
     * @post g_mzarch_main.reset_request je true; reset proběhne před další
     *       instrukcí (mzarch_main_reset(), mimo jiné i unicard_reset()).
     *       Na rozdíl od resetu z UI nezruší běh na snímky (MCP run(frames)):
     *       cíl ve snímcích platí dál (gdg_reset() čítač snímků nenuluje).
     */
    extern void mzarch_main_hw_reset_request(void);
    extern void mzarch_main_insideop_iorq(void);
    extern void mzarch_main_insideop_mreq(void);
    extern void mzarch_main_insideop_mreq_e00x(void);
    extern void mzarch_main_insideop_mreq_mz700_vramctrl(void);
    extern void mzarch_main_insideop_mreq_mz800_vramctrl_read(void);
    extern void mzarch_main_insideop_mreq_mz800_vramctrl_write(void);
    extern void mzarch_main_insideop_iorq_psg_write(void);

    /**
     * @brief Čekací takty zápisu na porty GDG 0CCh až 0CFh (jen build MZ-800).
     *
     * GDG drží /WAIT i u zápisu na své porty WF, RF, DMD a 0CFh, dokud není
     * vyřízený předchozí zápis CPU do VRAM (WRITE FF modelu mz800_vramwait.h).
     * V režimu MZ-700 se zápis ve viditelné části řádku vyřídí až v zatemnění,
     * takže OUT krátce po zápisu na obrazovku čeká do konce viditelné části.
     * Změřeno na MZ-800 (emu-experiments gdg-meas, čtvrté měření): porty 0CCh,
     * 0CDh, 0CEh a 06CFh čekají, /IORQ končí 976 až 980 px po hraně /HSYN;
     * port 0F0h nečeká.
     *
     * Volá se z obsluhy zápisu na port po mzarch_main_insideop_iorq() a před
     * provedením zápisu. Přidá čekací takty a posune čas GDG na nový konec
     * M-cyklu. Při zápisu debuggeru mezi instrukcemi (cpu->op_tstate == 0)
     * nedělá nic, aby ladicí příkaz neposouval čas emulace.
     *
     * @pre Emu vlákno; čas GDG je konec M-cyklu zápisu bez čekacích taktů.
     * @post Čas GDG je konec M-cyklu včetně čekacích taktů; události do té
     *       chvíle jsou zpracované.
     */
    extern void mzarch_main_insideop_iorq_gdg_write(void);

    /**
     * @brief Nahlásí podtečení tiků při uzavření snímku (pojistka).
     *
     * Volá ji jen makro gdg_on_screen_done_event(), když
     * g_gdg.total_elapsed.ticks < VIDEO_SCREEN_TICKS. To za správného běhu
     * nenastane: znamená to, že se konec snímku zpracoval dvakrát. Funkce
     * vypíše varování na stderr (prvních 8 výskytů, u osmého navíc oznámí, že
     * další potlačí); srovnání
     * tiků na 0 dělá volající makro.
     *
     * @param ticks Hodnota g_gdg.total_elapsed.ticks před odečtem.
     *
     * @pre Volá se z EMU vlákna. Mimo hot path (nejvýš jednou za snímek).
     * @par Side effects Výpis na stderr, interní čítač výskytů.
     */
    extern void mzarch_main_report_screen_done_underflow(unsigned ticks);

    /**
     * @brief Znovu vybere nejbližší čekající událost do g_mzarch_main.event.
     *
     * Pro zařízení, které uvnitř instrukce změnilo čas své už naplánované
     * události na pozdější (dřívější čas lze převzít přímo). Vybírá z týchž
     * zdrojů jako plánovač po zpracování události (GDG, CTC0, PIO-Z80,
     * 20ms časovač).
     *
     * @pre Emu vlákno uvnitř instrukce, nebo pauza. Čekající události všech
     *      zdrojů mají platný čas.
     * @post g_mzarch_main.event je nejbližší z čekajících událostí; vynucená
     *       událost (jméno >= MZEVENT_BREAK) zůstává beze změny.
     */
    extern void mzarch_main_requeue_event(void);

    /**
     * @brief Nastaví polohu zadního přepínače SW1 (MZ-700 / MZ-800 mód).
     *
     * Mění jen stav přepínače, ne aktuální mód GDG - ten přepíná ROM
     * nebo program podle bitu 1 Status registru (typicky po resetu).
     *
     * @param mode Nová poloha přepínače.
     *
     * @note Na MZ-700 (MZARCH == 700) nic nedělá.
     * @pre Emu vlákno (menu zásah zařadí přes mzarch_request_mode_sw_set())
     *      nebo inicializace před startem emulace (--mode-switch).
     */
    extern void mzarch_mode_sw_set(en_MZ800_MODE_SW mode);

    /**
     * @brief Převede hodnotu volby --mode-switch na polohu přepínače SW1.
     *
     * @param text Hodnota volby: "700" (MZ-700 mód) nebo "800" (MZ-800 mód).
     * @param out Výstup: poloha přepínače; při chybě se nemění.
     * @return true při úspěchu; při neplatné nebo chybějící hodnotě vypíše
     *         chybu na stderr (anglicky) a vrátí false.
     */
    extern bool mzarch_mode_sw_parse_cli(const char *text, en_MZ800_MODE_SW *out);

    /**
     * @brief Hodnota CLI volby s cestou souboru převedená do UTF-8.
     *
     * Interní cesty emulátoru jsou v UTF-8 (GLib). Na Windows je ale `argv`
     * v ANSI kódové stránce procesu, takže se tam hodnota vezme z UTF-16
     * příkazové řádky (g_win32_get_command_line()), bezeztrátově i pro znaky
     * mimo ANSI kódovou stránku. Hledá se stejně jako v sdlapp_options: token
     * přesně `name` (hodnota v dalším tokenu), nebo `name=hodnota`. Jinde
     * (a když se na Windows volba nenajde) vrátí kopii sdlapp_option_value().
     *
     * @param name Jméno volby včetně `--` (např. "--record", "--cmt").
     * @return Nově alokovaná hodnota v UTF-8 (uvolnit g_free), nebo NULL,
     *         pokud volba nemá hodnotu.
     * @pre sdlapp_options_init() už proběhlo.
     * @note Bez vedlejších efektů, volatelné z libovolného vlákna.
     */
    extern char *mzarch_cli_option_value_utf8(const char *name);

    /**
     * @brief Hodnota n-tého výskytu opakovatelné CLI volby převedená do UTF-8.
     *
     * Jako mzarch_cli_option_value_utf8(), jen pro výskyt @p n v pořadí
     * příkazové řádky (obě formy zápisu, `name hodnota` i `name=hodnota`,
     * jako sdlapp_option_value_nth()). Na Windows se hodnota vezme z UTF-16
     * příkazové řádky, jinde (a když se tam výskyt nenajde) kopie
     * sdlapp_option_value_nth().
     *
     * @param name Jméno volby včetně `--` (např. "--fdd").
     * @param n Pořadí výskytu od 0.
     * @return Nově alokovaná hodnota v UTF-8 (uvolnit g_free), nebo NULL,
     *         pokud výskyt neexistuje nebo nemá hodnotu.
     * @pre sdlapp_options_init() už proběhlo.
     * @note Bez vedlejších efektů, volatelné z libovolného vlákna.
     */
    extern char *mzarch_cli_option_value_utf8_nth(const char *name, int n);

    /**
     * @brief Vynutí kompletní překreslení obrazovky emulátoru z aktuálního
     *        stavu VRAM/GDG (border i screen), nezávisle na debuggeru.
     *
     * Přegeneruje celý framebuffer (MZ-700 i MZ-800 cesta dle aktuálního
     * DMD režimu), označí framebuffer state jako změněný a dokončí snímek,
     * takže SDL consumer obraz skutečně překreslí i v pauze. Core varianta
     * původní debugger-only @c debugger_forced_screen_update() - dostupná i
     * v buildu bez debuggeru (volá ji snapshot load po obnově stavu).
     *
     * @pre Volá se v safe-pointu: z emu vlákna mezi instrukcemi (dbgapi
     *      handlery vč. DBGAPI_CMD_SCREEN_REFRESH z Ctrl+R / menu debuggeru,
     *      krok debuggeru), nebo před startem emu vlákna.
     * @note Snapshot load z UI dialogu (snapshot_load_dialog.cpp, quickload)
     *      ji volá z UI vlákna v pauze; souběh s příkazy fronty, které
     *      framebuffer plní také, není vyloučen [neověřeno] - mimo rozsah
     *      ui-thread-writes T6 (okna mimo debugger).
     */
    extern void mzarch_forced_full_screen_refresh(void);

    /**
     * @brief Jsou příznaky per-event bloku na hranici vyřízené?
     *
     * Invariant (ARCHITEKTURA oddíl 7, měření S3): na hranici (v bráně před
     * instrukcí i na vstupu do pauzy) jsou příznaky ohlášení konce snímku
     * (bod B_f záznamu vstupů, bod B_f sítě karty Unicard, per-frame háčky debuggeru) nulové, protože je
     * per-event blok vyřídí hned za instrukcí, která konec snímku zpracovala.
     * Checkpoint uprostřed snímku spoléhá na to, že tyto příznaky nenese.
     *
     * @return true = nulové (checkpoint smí vzniknout).
     * @pre Emu vlákno.
     */
    extern bool mzarch_main_boundary_flags_idle(void);

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /**
     * @name Maska háčků po instrukci
     *
     * Hlavní smyčka po každém z80_step() čte jedinou proměnnou
     * g_mzarch_post_insn_hooks; nulová = žádný háček, žádná další práce.
     * Bity přepočítává mzarch_post_insn_hooks_recompute() na studených
     * cestách (start a stop diagnostiky), nikdy instrukční smyčka.
     * Nový konzument = nový bit + jeho test v recompute a v rozbočovači
     * mzarch_main_post_instruction_hooks() (mzarch.c).
     * @{
     */
#define MZARCH_POST_INSN_CPUTRACK    (1u << 0) /**< trace-suite cputrack (g_cputrack_active) */
#define MZARCH_POST_INSN_PROFILER_PC (1u << 1) /**< profiler podle PC (g_profiler_pc_active) */
#define MZARCH_POST_INSN_COVERAGE    (1u << 2) /**< pokrytí kódu (g_coverage_active, coverage_hook.h) */

    /**
     * @brief Informace o právě dokončené instrukci pro háčky po instrukci.
     *
     * Rozbočovač ji spočítá jednou po z80_step() a předá ji všem aktivním
     * konzumentům, aby si ji nepočítal každý zvlášť.
     *
     * @invariant `pc` je adresa začátku kroku (g_mzarch_main.instruction_addr),
     *            `next_pc` je cpu->pc po kroku, před případným přijetím
     *            přerušení (přerušení se přijímá až v bloku událostí).
     * @note Platí jen po dobu volání háčků; konzument si ukazatel neukládá.
     */
    typedef struct st_MZARCH_INSN_INFO
    {
        uint16_t pc;      /**< Adresa začátku vykonaného kroku. */
        uint16_t next_pc; /**< PC po kroku (u HALT stejné jako pc). */
        uint32_t tstates; /**< T-stavy kroku včetně WAIT. */
        uint32_t wait;    /**< Čekací stavy kroku (g_mzarch_main.instruction_wait_tstates). */
    } st_MZARCH_INSN_INFO;

    /** @brief Aktivní háčky po instrukci (bity MZARCH_POST_INSN_*); 0 = žádný. */
    extern uint32_t g_mzarch_post_insn_hooks;

    /**
     * @brief Přepočítá g_mzarch_post_insn_hooks z příznaků konzumentů.
     *
     * Volají ji cesty, které mění příznak aktivity konzumenta
     * (cputrack_recompute_active(), profiler_pc_set_active()).
     *
     * @pre Volá se mimo instrukční smyčku (studená cesta).
     * @post Bit konzumenta je nastaven právě tehdy, když je konzument aktivní.
     * @note Zápis jedné proměnné bez zámku, stejně jako dosavadní příznaky
     *       konzumentů; emu vlákno ho uvidí nejpozději v další instrukci.
     */
    extern void mzarch_post_insn_hooks_recompute(void);
    /** @} */
#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#define mz800_main_get_instruction_start_ticks() (g_gdg.total_elapsed.ticks - g_mzarch_main.instruction_insideop_sync_ticks) /* muze legalne vracet i zaporne cislo! */

/**
 * @brief Uvede oscilátor blikání kurzoru do stavu po zapnutí a po resetu stroje.
 *
 * @pre GDG je inicializovaný (čte gdg_get_total_ticks()).
 * @post PC6 je v nule a naběhne po CURSOR556_LOW_US.
 */
#define mz800_main_cursor_timer_init()                                                \
    {                                                                                 \
        g_mzarch_main.cursor_timer = 0;                                               \
        cursor556_init(&g_mzarch_main.cursor556, gdg_get_total_ticks(), GDGCLK_BASE); \
    }

/**
 * @brief Nastaví úroveň nulování oscilátoru blikání kurzoru (PA7 obvodu 8255).
 *
 * @param active Nenulová hodnota = nulování aktivní (PA7 = 0).
 * @pre Volá jen emulační vlákno.
 * @post Při aktivním nulování je čítač snímků pro otisk (cursor_timer) nulový.
 */
#define mz800_main_cursor_timer_set_reset(active)                                                    \
    {                                                                                                \
        const unsigned cursor_reset_active_ = (active);                                              \
        if (cursor_reset_active_) g_mzarch_main.cursor_timer = 0;                                    \
        cursor556_set_reset(&g_mzarch_main.cursor556, gdg_get_total_ticks(), GDGCLK_BASE, cursor_reset_active_); \
    }

/**
 * @brief Stav signálu blikání kurzoru (PC6 obvodu 8255) v současném čase: 0 nebo 1.
 *
 * Stav oscilátoru nemění.
 */
#define mz800_main_get_cursor_timer_state() \
    cursor556_peek(&g_mzarch_main.cursor556, gdg_get_total_ticks(), GDGCLK_BASE)

#define MZ800_MAIN_SET_EVENT(e, t)          \
    {                                       \
        g_mzarch_main.event.event_name = e; \
        g_mzarch_main.event.ticks = t;      \
    }

#ifdef __cplusplus
}
#endif

#endif /* MZARCH_H */
