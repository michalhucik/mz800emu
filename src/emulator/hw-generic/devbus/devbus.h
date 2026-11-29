/**
 * @file   devbus.h
 * @brief  Sběrnice volitelných zařízení (devbus) - arch-neutrální jádro.
 *
 * Registr volitelných zařízení (karet) s deskriptorem, volbami v INI,
 * životním cyklem, dispečerskými tabulkami (porty IORQ, MMIO snoop zápisu),
 * video háčky, snapshotem a sekundárními video výstupy.
 *
 * Jádro nezná CPU ani paměť konkrétní platformy: zná jen adaptér
 * (st_DEVBUS_ARCH_OPS), který mu při devbus_init() předá platforma.
 * V D1 ho inicializuje jen adaptér MZ-700 (mzarch/mz700/devbus/); na MZ-800
 * a MZ-1500 se jádro přeloží, ale nikdo ho nezavolá (devbus_is_initialized()
 * vrací false, žádná sekce INI, komponenta snapshotu ani menu).
 *
 * Pravidla vypnutého stavu (bez připojeného zařízení): jádro nic nemění na
 * horké cestě. Adaptér se o potřebě obálek dozví přes
 * st_DEVBUS_ARCH_OPS::hooks_changed() a vymění callbacky CPU a pointer
 * kreslení řádku; v instrukční smyčce ani v přístupu do paměti nepřibude
 * žádná podmínka.
 *
 * Vlákna: registr (deskriptory) se plní jen v emu vlákně do devbus_start()
 * a pak je neměnný, takže ho UI, MCP a katalog I/O smějí číst bez zámku.
 * Dynamický stav (připojení, volby, tabulky) mění jen emu vlákno (zásahy
 * device_request, dbgapi pod zámkem stavu zařízení) nebo load snapshotu při
 * zastavené emulaci; UI ho čte pod device_state_lock().
 *
 * Postup přidání zařízení: devdoc/devbus.md.
 *
 * @par Licence: GPLv3
 */

#ifndef DEVBUS_H
#define DEVBUS_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "snapshot/snapshot.h"
#include "debugger/io_catalog.h"
#include "devbus_resolve.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------------- */
/*                               Konstanty                                   */
/* ------------------------------------------------------------------------- */

/** @brief Strop statického registru zařízení. */
#define DEVBUS_MAX_DEVICES 8

/** @brief Nejvyšší počet voleb jednoho zařízení (bez rezervovaného "connected"). */
#define DEVBUS_MAX_OPTIONS 16

/** @brief Nejvyšší počet rozsahů portů jednoho zařízení. */
#define DEVBUS_MAX_PORT_RANGES 4

/** @brief Nejvyšší počet MMIO rozsahů jednoho zařízení. */
#define DEVBUS_MAX_MMIO_RANGES 4

/** @brief Nejvyšší počet regionů paměti jednoho zařízení (sub_id = slot * 16 + index). */
#define DEVBUS_MAX_REGIONS 4

/** @brief Nejvyšší počet sekundárních video výstupů jednoho zařízení. */
#define DEVBUS_MAX_VOUTS 2

/** @brief Nejvyšší délka id zařízení a klíče volby (bez nuly). */
#define DEVBUS_ID_MAX 15

/** @brief Nejvyšší délka názvu sekce INI zařízení (bez nuly). */
#define DEVBUS_INI_SECTION_MAX 31

/** @brief Jádro MZ-700 (exe PAL i NTSC). */
#define DEVBUS_PLATFORM_MZ700  (1u << 0)
/** @brief Rezerva, D1 neinicializuje. */
#define DEVBUS_PLATFORM_MZ800  (1u << 1)
/** @brief Rezerva, D1 neinicializuje. */
#define DEVBUS_PLATFORM_MZ1500 (1u << 2)

/**
 * @brief Výsledek operací devbus (záporné = chyba).
 */
typedef enum en_DEVBUS_RESULT {
    DEVBUS_OK = 0,               /**< Úspěch (devbus_register() vrací místo něj číslo slotu >= 0). */
    DEVBUS_ERR_INVALID = -1,     /**< Chybný argument nebo deskriptor. */
    DEVBUS_ERR_FULL = -2,        /**< Registr je plný (DEVBUS_MAX_DEVICES). */
    DEVBUS_ERR_EXISTS = -3,      /**< Id už je registrované. */
    DEVBUS_ERR_CONFLICT = -4,    /**< Kolize portu, MMIO rozsahu nebo video háčku. */
    DEVBUS_ERR_UNSUPPORTED = -5, /**< Platforma nebo druh háčku není podporován (i devbus bez inicializace). */
    DEVBUS_ERR_NOT_FOUND = -6,   /**< Neznámé id nebo slot. */
    DEVBUS_ERR_DEVICE = -7,      /**< connect() nebo init() zařízení selhal; zůstává odpojené. */
} en_DEVBUS_RESULT;

/* ------------------------------------------------------------------------- */
/*                                 Volby                                     */
/* ------------------------------------------------------------------------- */

/**
 * @brief Typ volby zařízení.
 */
typedef enum en_DEVBUS_OPT_TYPE {
    DEVBUS_OPT_BOOL = 0,   /**< 0 / 1, v INI BOOL. */
    DEVBUS_OPT_KEYWORD,    /**< Index do pole klíčových slov, v INI klíčové slovo. */
    DEVBUS_OPT_UNSIGNED,   /**< Číslo v rozsahu min..max, v INI UNSIGNED. */
} en_DEVBUS_OPT_TYPE;

/**
 * @brief Kdy se změna volby projeví.
 */
typedef enum en_DEVBUS_OPT_APPLY {
    DEVBUS_APPLY_LIVE = 0,  /**< Ihned: u připojeného zařízení option_changed() za běhu. */
    DEVBUS_APPLY_CONNECT,   /**< Při příštím připojení (např. obsah RAM po zapnutí). */
} en_DEVBUS_OPT_APPLY;

/**
 * @brief Volba zařízení = prvek INI v sekci zařízení + položka v GUI a MCP.
 *
 * @invariant key odpovídá [a-z][a-z0-9_]{0,14}, není "connected" a je
 *            v rámci zařízení unikátní; def je platná hodnota podle typu
 *            (BOOL 0/1, KEYWORD index < počet slov, UNSIGNED min..max);
 *            keyword_labels je NULL, nebo (jen u KEYWORD) má nenulový
 *            popisek pro každé klíčové slovo.
 * @note Vlastnictví: statická data zařízení (žijí do konce procesu).
 */
typedef struct st_DEVBUS_OPTION {
    const char *key;              /**< INI klíč; zároveň klíč v MCP a snapshotu. */
    const char *label;            /**< Anglický msgid (UI ho překládá, soubor UI zařízení ho značí N_()). */
    en_DEVBUS_OPT_TYPE type;      /**< Typ hodnoty. */
    unsigned def;                 /**< Výchozí hodnota: 0/1, index klíčového slova, číslo. */
    unsigned min;                 /**< Jen UNSIGNED: nejmenší hodnota. */
    unsigned max;                 /**< Jen UNSIGNED: největší hodnota. */
    const char *const *keywords;  /**< Jen KEYWORD: slova pro INI zakončená NULL ([a-z0-9_]). */
    en_DEVBUS_OPT_APPLY apply;    /**< Kdy se změna projeví. */
    /**
     * Jen KEYWORD, nepovinné: anglické msgid popisků hodnot pro menu
     * (stejný počet a pořadí jako keywords, soubor UI zařízení je značí
     * N_()). NULL = menu ukazuje klíčová slova z INI. INI, MCP a snapshot
     * pracují vždy s klíčovými slovy.
     */
    const char *const *keyword_labels;
} st_DEVBUS_OPTION;

/* ------------------------------------------------------------------------- */
/*                        Model datové sběrnice                              */
/* ------------------------------------------------------------------------- */

/* en_DEVBUS_DRIVE, en_DEVBUS_CONFLICT, en_DEVBUS_IDLE a jejich jména:
 * devbus_resolve.h (čistý modul bez závislostí, sdílený s MCP a testy). */

/* ------------------------------------------------------------------------- */
/*                               I/O porty                                   */
/* ------------------------------------------------------------------------- */

/**
 * @brief Rozsah portů zařízení (dekód podle dolního bajtu adresy, jako dnes).
 *
 * Handlery volá emu vlákno z obálky portového callbacku CPU po
 * mzarch_main_insideop_iorq() (čas je srovnaný s paprskem), takže smějí
 * volat devbus_cpu_wait() a devbus_time_ticks().
 *
 * read a write volá stejnou cestou i debugger (MCP io_read / io_write,
 * okno I/O, podmínka nebo akce breakpointu s port[N]!), a to uvnitř
 * devbus_debugger_access_begin() / devbus_debugger_access_end().
 * devbus_cpu_wait() se pak ignoruje; handler, který chce rozlišit i jiné
 * vedlejší efekty, se zeptá devbus_access_is_debugger().
 *
 * Čtení (read, peek) dostane v @c *driven masku bitů, které rozsah podle
 * deklarace budí (0FFh u TRISTATE, drive_mask u PARTIAL), a smí ji snížit:
 * "teď budím jen tyto bity" (K&P při čtení R31 vrátí 0). Jádro masku
 * s deklarací znovu ořízne, nebuzené bity doplní z hodnoty nebuzené
 * sběrnice platformy (en_DEVBUS_IDLE) a případný souběh s jiným budičem
 * vyřeší podle politiky. Handler, který masku nemění, budí vždy vše.
 *
 * @invariant first <= last; žádný port rozsahu neobsluhuje statický switch
 *            platformy (st_DEVBUS_ARCH_OPS::port_is_static); read != NULL
 *            právě tehdy, když drive != DEVBUS_DRIVE_NONE; drive není
 *            UNKNOWN; PARTIAL má drive_mask != 0.
 */
typedef struct st_DEVBUS_PORT_RANGE {
    uint8_t first;                                          /**< První port (včetně). */
    uint8_t last;                                           /**< Poslední port (včetně). */
    en_DEVBUS_DRIVE drive;                                  /**< Výstupní stupeň při IN (NONE = jen zápis). */
    uint8_t drive_mask;                                     /**< Jen PARTIAL: bity, které rozsah budí; jinak se ignoruje. */
    uint8_t (*read)(void *ctx, uint16_t port, uint8_t *driven); /**< IN; NULL = nebudí (drive NONE). */
    uint8_t (*peek)(void *ctx, uint16_t port, uint8_t *driven); /**< Čtení bez vedlejšího efektu (debugger); NULL = nepřispívá. */
    void    (*write)(void *ctx, uint16_t port, uint8_t v);  /**< OUT; NULL = zápis se ignoruje. */
} st_DEVBUS_PORT_RANGE;

/** @brief Nejvyšší počet připojených vlastníků jednoho portu. */
#define DEVBUS_MAX_PORT_OWNERS 4

/**
 * @brief Jeden vlastník portu v záložní tabulce.
 */
typedef struct st_DEVBUS_PORT_OWNER {
    const st_DEVBUS_PORT_RANGE *range; /**< Rozsah připojeného zařízení. */
    void *ctx;                         /**< Kontext zařízení pro handlery. */
    uint8_t slot;                      /**< Slot zařízení (pro ladění a Bus Map). */
} st_DEVBUS_PORT_OWNER;

/**
 * @brief Slot záložní tabulky portů: seznam vlastníků v pořadí připojení.
 * @invariant count == 0 právě tehdy, když port nepatří žádnému připojenému
 *            zařízení; count <= DEVBUS_MAX_PORT_OWNERS; owner[0..count-1]
 *            jsou platní.
 */
typedef struct st_DEVBUS_PORT_SLOT {
    uint8_t count;                                     /**< Počet vlastníků. */
    st_DEVBUS_PORT_OWNER owner[DEVBUS_MAX_PORT_OWNERS]; /**< Vlastníci v pořadí připojení. */
} st_DEVBUS_PORT_SLOT;

/**
 * @brief Záložní tabulka 256 portů (index = dolní bajt adresy).
 *
 * Zapisuje ji jen devbus_connect() / devbus_disconnect() (emu vlákno);
 * čte ji obálka portového callbacku adaptéru.
 */
extern st_DEVBUS_PORT_SLOT g_devbus_ports[256];

/* ------------------------------------------------------------------------- */
/*                          MMIO (snoop zápisu)                              */
/* ------------------------------------------------------------------------- */

/** @brief Stav mapy: horní oblast mapovaná (MZ-700: OUT 0E3h / 0E4h, reset). */
#define DEVBUS_MMIO_MAPPED    (1u << 0)
/** @brief Stav mapy: na MMIO okně je DRAM (MZ-700: po OUT 0E1h). */
#define DEVBUS_MMIO_DRAM      (1u << 1)
/** @brief Maska stavů mapy. */
#define DEVBUS_MMIO_WHEN_MASK (DEVBUS_MMIO_MAPPED | DEVBUS_MMIO_DRAM)
/** @brief Zápis instrukcí CPU (handler smí volat devbus_cpu_wait()). */
#define DEVBUS_ACC_CPU        (1u << 8)
/** @brief Zápis debuggeru / MCP (bez synchronizace s paprskem). */
#define DEVBUS_ACC_DEBUGGER   (1u << 9)
/** @brief V okamžiku zápisu platí Prohibited (MZ-700: OUT 0E5h). */
#define DEVBUS_ACC_PROHIBITED (1u << 10)

/**
 * @brief MMIO rozsah: pozorovaný zápis a volitelně čtecí cesta.
 *
 * Handler zápisu dostane v @c flags stav mapy (DEVBUS_MMIO_MAPPED nebo
 * DEVBUS_MMIO_DRAM) a druh přístupu (DEVBUS_ACC_*). V CPU cestě volá adaptér
 * před prvním handlerem synchronizaci času (st_DEVBUS_ARCH_OPS::mmio_sync).
 * Chování desky zápis nemění (deska jde první).
 *
 * Rozsah s drive != NONE má čtecí cestu: read / peek se stejným
 * kontraktem @c *driven jako u portů (st_DEVBUS_PORT_RANGE); deska je
 * při čtení další budič, když adresu dekóduje
 * (st_DEVBUS_ARCH_OPS::mmio_board_driven). Adaptér instaluje obálku čtení
 * paměti jen s připojeným rozsahem s budičem (st_DEVBUS_HOOKS::mmio_read).
 *
 * @invariant first <= last; pro každý stav v when_default leží rozsah v okně
 *            platformy pro ten stav (MZ-700: MAPPED 0E009h-0EFFFh, DRAM
 *            0E000h-0EFFFh); write != NULL nebo read != NULL; read != NULL
 *            právě tehdy, když drive != NONE; drive není UNKNOWN; PARTIAL
 *            má drive_mask != 0.
 */
typedef struct st_DEVBUS_MMIO_RANGE {
    uint16_t first;         /**< První adresa (včetně). */
    uint16_t last;          /**< Poslední adresa (včetně). */
    unsigned when_default;  /**< Výchozí maska DEVBUS_MMIO_MAPPED | DEVBUS_MMIO_DRAM (0 = neaktivní). */
    en_DEVBUS_DRIVE drive;  /**< Výstupní stupeň při čtení (NONE = jen snoop zápisu). */
    uint8_t drive_mask;     /**< Jen PARTIAL: bity, které rozsah budí. */
    void (*write)(void *ctx, uint16_t addr, uint8_t value, unsigned flags); /**< Pozorovaný zápis; NULL = nic. */
    uint8_t (*read)(void *ctx, uint16_t addr, unsigned flags, uint8_t *driven); /**< Čtení CPU; NULL u NONE. */
    uint8_t (*peek)(void *ctx, uint16_t addr, unsigned flags, uint8_t *driven); /**< Čtení bez vedlejšího efektu; NULL = nepřispívá. */
} st_DEVBUS_MMIO_RANGE;

/* ------------------------------------------------------------------------- */
/*                                 Video                                     */
/* ------------------------------------------------------------------------- */

/**
 * @brief Vrátí aktuální 4 kB generátor znaků ve formátu CG-ROM.
 *
 * Formát MZ-700: 2 sady x 256 znaků x 8 B, levý bod = bit 0. Volá se jednou
 * za vykreslovaný řádek (emu vlákno, uvnitř zpracování události GDG).
 *
 * @param ctx Kontext zařízení.
 * @return Ukazatel na 4096 B platný aspoň do dalšího volání; nikdy NULL.
 */
typedef const uint8_t *(*devbus_glyph_fn)(void *ctx);

/**
 * @brief Vykreslí jeden řádek plátna MZ-700.
 *
 * @param ctx      Kontext zařízení.
 * @param canvas_y 0 .. VIDEO_CANVAS_HEIGHT - 1.
 * @param cg       Platný generátor znaků (zdroj glyfů, nebo g_rom.cgrom).
 * @param dst      Začátek řádku plátna ve framebufferu (VIDEO_CANVAS_WIDTH
 *                 bajtů, hodnoty IGRB jako devbus_mz700_colormap[]).
 * @pre Emu vlákno, uvnitř zpracování události GDG. Nesmí měnit stav stroje.
 */
typedef void (*devbus_row_fn)(void *ctx, unsigned canvas_y, const uint8_t *cg, uint8_t *dst);

/**
 * @brief Video háčky zařízení.
 * @invariant Aspoň jeden z ukazatelů je nenulový; připojený smí být nejvýš
 *            jeden glyph_source a nejvýš jeden render_row.
 */
typedef struct st_DEVBUS_VIDEO_OPS {
    devbus_glyph_fn glyph_source;  /**< NULL = nemění glyfy (SUC). */
    devbus_row_fn   render_row;    /**< NULL = nemění rozložení (PCG-700). */
} st_DEVBUS_VIDEO_OPS;

/**
 * @brief Barvy MZ-700: index 0-7 -> hodnota IGRB v pixbuf.
 *
 * Shodné s c_MZ700_COLORMAP (mzarch/mz700/gdg/mz700_framebuffer.c).
 */
extern const uint8_t devbus_mz700_colormap[8];

/* ------------------------------------------------------------------------- */
/*                                Regiony                                    */
/* ------------------------------------------------------------------------- */

/**
 * @brief Paměť zařízení pro Memory Browser a MCP region_read / region_write.
 * @invariant name je ASCII anglicky; size > 0; data != NULL.
 */
typedef struct st_DEVBUS_REGION {
    const char *name;                 /**< Např. "PCG-700 RAM (2 KB)". */
    uint32_t size;                    /**< Velikost v bajtech. */
    int writable;                     /**< Nenulové = debugger smí zapisovat. */
    uint8_t *(*data)(void *ctx);      /**< Přímý ukazatel na paměť zařízení (emu vlákno). */
    void (*on_write)(void *ctx, uint32_t off, uint32_t len); /**< Po zápisu debuggerem; NULL = nic. */
} st_DEVBUS_REGION;

/* ------------------------------------------------------------------------- */
/*                                Snapshot                                   */
/* ------------------------------------------------------------------------- */

/**
 * @brief Kontext snapshotu předávaný zařízení (soubory pod "devices/devbus/<id>/").
 *
 * Neprůhledný typ; platí jen během volání save() / load().
 */
typedef struct st_DEVBUS_SNAP st_DEVBUS_SNAP;

/**
 * @brief Stav zařízení pro snapshot.
 * @invariant version >= 1, save a load nenulové.
 */
typedef struct st_DEVBUS_SNAP_OPS {
    uint32_t version;  /**< Verze stavu zařízení (od 1); zvýšit při změně formátu. */
    /** @brief Uloží stav (jen připojené zařízení). Výstup hostitele (vout) neukládat. */
    en_SNAPSHOT_RESULT (*save)(void *ctx, st_DEVBUS_SNAP *s);
    /** @brief Načte stav verze @p version (<= version); chybějící pole = výchozí hodnota. */
    en_SNAPSHOT_RESULT (*load)(void *ctx, st_DEVBUS_SNAP *s, uint32_t version);
} st_DEVBUS_SNAP_OPS;

/* ------------------------------------------------------------------------- */
/*                            Životní cyklus                                 */
/* ------------------------------------------------------------------------- */

/**
 * @brief Callbacky životního cyklu.
 *
 * Volá je emu vlákno, nebo vlákno nahrávající snapshot při zastavené
 * emulaci. NULL = nic (connect() NULL = úspěch).
 */
typedef struct st_DEVBUS_LIFECYCLE {
    int  (*init)(void *ctx);        /**< Jednou při registraci: alokace, výchozí stav. 0 = OK. Slot už vrací devbus_find(). */
    int  (*connect)(void *ctx);     /**< Zapnutí napájení zařízení (obsah RAM podle voleb). 0 = OK. */
    void (*reset)(void *ctx);       /**< Signál RESET stroje (mzarch_main_reset). */
    void (*disconnect)(void *ctx);  /**< Odpojení; háčky už jsou odpojené. */
    void (*destroy)(void *ctx);     /**< Konec procesu (devbus_exit()). */
    void (*option_changed)(void *ctx, unsigned opt, unsigned value); /**< Jen APPLY_LIVE u připojeného zařízení. */
    void (*frame_done)(void *ctx);  /**< Konec snímku (jen připojené zařízení); nesmí volat insideop (I/O, VRAM). */
    void (*after_load)(void *ctx);  /**< Po načtení celého snapshotu: odvozený stav, překreslení. */
    void (*rom_changed)(void *ctx); /**< Změna ROM / CG-ROM (rom_reinstall), jen připojené zařízení. */
} st_DEVBUS_LIFECYCLE;

/* ------------------------------------------------------------------------- */
/*                               Deskriptor                                  */
/* ------------------------------------------------------------------------- */

/**
 * @brief Neměnný popis zařízení (statická data zařízení).
 *
 * @invariant id odpovídá [a-z][a-z0-9_]{0,14}, je unikátní a stabilní napříč
 *            verzemi (klíč snapshotu i MCP kind); ini_section odpovídá
 *            [A-Z0-9_]{1,31} a nekoliduje s existující sekcí INI.
 * @note Vlastnictví: deskriptor i pole v něm patří zařízení a musí žít do
 *       konce procesu, devbus ukládá jen ukazatele.
 */
typedef struct st_DEVBUS_DEVICE_DESC {
    const char *id;                       /**< Např. "pcg700". */
    const char *name;                     /**< Anglický název pro UI (msgid) a MCP. */
    const char *ini_section;              /**< Např. "PCG700". */
    unsigned platforms;                   /**< Maska DEVBUS_PLATFORM_*. */
    const st_DEVBUS_OPTION *options;      /**< Volby (smí být NULL při option_count 0). */
    unsigned option_count;                /**< Počet voleb (<= DEVBUS_MAX_OPTIONS). */
    const st_DEVBUS_PORT_RANGE *ports;    /**< Rozsahy portů. */
    unsigned port_count;                  /**< Počet rozsahů (<= DEVBUS_MAX_PORT_RANGES). */
    const st_DEVBUS_MMIO_RANGE *mmio;     /**< MMIO rozsahy. */
    unsigned mmio_count;                  /**< Počet rozsahů (<= DEVBUS_MAX_MMIO_RANGES). */
    const st_DEVBUS_VIDEO_OPS *video;     /**< NULL = obraz nemění. */
    const st_DEVBUS_REGION *regions;      /**< Regiony paměti pro debugger. */
    unsigned region_count;                /**< Počet regionů (<= DEVBUS_MAX_REGIONS). */
    const st_IO_PORT_DESC *io_catalog;    /**< Popisy portů / MMIO pro okno I/O. */
    unsigned io_catalog_count;            /**< Počet popisů. */
    st_DEVBUS_SNAP_OPS snap;              /**< Stav pro snapshot (povinné). */
    const st_DEVBUS_LIFECYCLE *ops;       /**< Životní cyklus (povinné). */
} st_DEVBUS_DEVICE_DESC;

/* ------------------------------------------------------------------------- */
/*                             Kolize čtení                                  */
/* ------------------------------------------------------------------------- */

/**
 * @brief Popis jedné kolize čtení (dva a více budičů na témže bitu).
 *
 * Vzniká jen s politikou AND nebo FIRST (REFUSE kolizní zařízení
 * nepřipojí). Jádro ji předá adaptéru (st_DEVBUS_ARCH_OPS::bus_conflict)
 * a uchová jako poslední kolizi (devbus_last_conflict()).
 *
 * @invariant count <= DEVBUS_MAX_PORT_OWNERS + 1 (deska + vlastníci);
 *            part[i].slot == -1 značí desku platformy.
 */
typedef struct st_DEVBUS_CONFLICT_INFO {
    uint16_t addr;        /**< Adresa portu (celá, A8-A15 z B) nebo MMIO adresa. */
    uint8_t mmio;         /**< 1 = MMIO čtení, 0 = IORQ IN. */
    uint8_t result;       /**< Hodnota, kterou CPU dostal. */
    uint8_t conflict;     /**< Bity buzené více budiči. */
    uint8_t driven;       /**< Sjednocení buzených bitů. */
    en_DEVBUS_CONFLICT policy; /**< Politika, podle které se výsledek složil. */
    uint64_t ticks;       /**< Čas emulace (devbus_time_ticks()). */
    unsigned count;       /**< Počet příspěvků. */
    struct {
        int8_t  slot;     /**< Slot zařízení, -1 = deska platformy. */
        uint8_t value;    /**< Vrácená hodnota. */
        uint8_t driven;   /**< Buzené bity příspěvku. */
    } part[DEVBUS_MAX_PORT_OWNERS + 1]; /**< Příspěvky v pořadí rezoluce. */
} st_DEVBUS_CONFLICT_INFO;

/* ------------------------------------------------------------------------- */
/*                                Adaptér                                    */
/* ------------------------------------------------------------------------- */

/**
 * @brief Adaptér platformy; jádro nezná CPU ani paměť, volá jen tyto funkce.
 *
 * @invariant Struktura žije do devbus_exit(); hooks_changed nenulové.
 */
typedef struct st_DEVBUS_ARCH_OPS {
    unsigned platform;                        /**< DEVBUS_PLATFORM_*. */
    bool (*port_is_static)(uint8_t port_lsb); /**< Port obsluhuje statický switch (NULL = žádný). */
    void (*hooks_changed)(void);              /**< Přepočítat CPU callbacky a pointer řádku. */
    void (*cpu_wait)(unsigned tstates);       /**< Implementace devbus_cpu_wait() (NULL = nic). */
    uint64_t (*time_ticks)(void);             /**< Implementace devbus_time_ticks() (NULL = 0). */
    void (*video_invalidate)(void);           /**< Implementace devbus_video_invalidate() (NULL = nic). */
    void (*mmio_sync)(void);                  /**< Srovnání času před MMIO handlerem v CPU cestě (NULL = nic). */
    uint16_t mmio_mapped_first;               /**< Okno MMIO ve stavu DEVBUS_MMIO_MAPPED (first > last = nepodporováno). */
    uint16_t mmio_mapped_last;                /**< Konec okna MAPPED (včetně). */
    uint16_t mmio_dram_first;                 /**< Okno MMIO ve stavu DEVBUS_MMIO_DRAM (first > last = nepodporováno). */
    uint16_t mmio_dram_last;                  /**< Konec okna DRAM (včetně). */
    uint8_t (*bus_latch)(void);               /**< Poslední bajt na datové sběrnici (regDBUS_latch) pro DEVBUS_IDLE_LATCH (NULL = 0). */
    bool (*mmio_board_driven)(uint16_t addr, unsigned flags); /**< Budí deska při čtení MMIO adresy ve stavu mapy z @p flags? (NULL = nebudí). */
    void (*bus_conflict)(const struct st_DEVBUS_CONFLICT_INFO *info); /**< Hlášení kolize čtení (iorqlog, Event Viewer, MCP); NULL = nic. */
} st_DEVBUS_ARCH_OPS;

/**
 * @brief Souhrn háčků připojených zařízení pro adaptér.
 *
 * Přepočítává ho jádro při každé změně připojení a devbus_mmio_set_when()
 * před voláním hooks_changed(). Čte ho adaptér (emu vlákno).
 *
 * @invariant ports == true, právě když g_devbus_ports má aspoň jeden obsazený
 *            slot, nebo platí model nebuzené sběrnice CONST (obálka doplní
 *            konstantu i portům bez zařízení); mmio == true, právě když
 *            existuje připojený MMIO rozsah s nenulovou maskou stavů;
 *            mmio_read == true, právě když takový rozsah má navíc
 *            drive != NONE (čtecí cestu).
 */
typedef struct st_DEVBUS_HOOKS {
    bool ports;               /**< Je potřeba obálka portových callbacků. */
    bool mmio;                /**< Je potřeba obálka zápisu do paměti. */
    bool mmio_read;           /**< Je potřeba obálka čtení paměti (MMIO rozsah s budičem). */
    devbus_glyph_fn glyph;    /**< Zdroj glyfů připojeného zařízení, nebo NULL. */
    void *glyph_ctx;          /**< Kontext zdroje glyfů. */
    devbus_row_fn row;        /**< Náhrada kreslení řádku, nebo NULL. */
    void *row_ctx;            /**< Kontext náhrady kreslení. */
} st_DEVBUS_HOOKS;

/** @brief Aktuální souhrn háčků (viz st_DEVBUS_HOOKS). */
extern st_DEVBUS_HOOKS g_devbus_hooks;

/**
 * @brief Inicializuje prázdný registr a uloží adaptér.
 * @param ops Adaptér platformy (statický, nesmí být NULL).
 * @pre Emu vlákno v mzarch_platform_fn_init() (jen adaptér MZ-700), nebo test.
 * @post devbus_is_initialized() == true; registr je prázdný a otevřený.
 */
void devbus_init(const st_DEVBUS_ARCH_OPS *ops);

/**
 * @brief Konec registrace: připojí zařízení, která mají v INI connected = 1.
 * @pre devbus_init(); emu vlákno na konci mzarch_platform_fn_init().
 * @post Registr je neměnný; selhání připojení vypíše varování a zařízení
 *       zůstane odpojené.
 */
void devbus_start(void);

/**
 * @brief Ukončí devbus: odpojí a zničí zařízení, vyprázdní registr.
 * @post devbus_is_initialized() == false; g_devbus_ports a g_devbus_hooks
 *       jsou prázdné. Sekce INI zůstávají v g_cfgmain, ale jejich elementy
 *       ukazují na vynulované úložiště: hodnoty pro INI je nutné sebrat
 *       před devbus_exit() (emulátor je sbírá v cfgmain_exit_core(), které
 *       běží před mzarch_platform_fn_exit(); soubor zapíše až hlavní vlákno
 *       v cfgmain_exit_finish() z textů zachycených sběrem, pozdější
 *       vynulování úložiště je nezmění). Bez inicializace nic nedělá.
 * @note Volá mzarch_platform_fn_exit() a testy (opakovaná inicializace).
 */
void devbus_exit(void);

/** @brief false na MZ-800 a MZ-1500 (devbus nikdo neinicializoval). */
bool devbus_is_initialized(void);

/**
 * @brief Zaregistruje zařízení, založí a načte jeho sekci INI, zavolá init().
 *
 * @param desc Deskriptor (statický).
 * @param ctx  Kontext předávaný všem callbackům zařízení.
 * @return Číslo slotu (>= 0) při úspěchu; DEVBUS_ERR_FULL, DEVBUS_ERR_EXISTS,
 *         DEVBUS_ERR_INVALID (chybný deskriptor, porty kolidující se
 *         statickými porty platformy, MMIO mimo okno, chybné volby,
 *         kolize sekce INI, registrace po devbus_start()),
 *         DEVBUS_ERR_UNSUPPORTED (devbus není inicializovaný, platforma
 *         není v masce, MMIO na platformě bez okna), DEVBUS_ERR_DEVICE
 *         (init() selhal; slot se uvolní).
 * @pre Emu vlákno v mzarch_platform_fn_init() po devbus_init(), před devbus_start().
 * @post Zařízení je odpojené; volby mají hodnoty z INI (jinak výchozí).
 */
int devbus_register(const st_DEVBUS_DEVICE_DESC *desc, void *ctx);

/**
 * @brief Připojí zařízení: kolize -> connect() -> tabulky -> hooks_changed().
 * @param slot Slot z devbus_register().
 * @return DEVBUS_OK (i když už připojené - pak beze změny a bez
 *         hooks_changed()), DEVBUS_ERR_NOT_FOUND, DEVBUS_ERR_CONFLICT
 *         (kolize s jiným připojeným zařízením: porty, MMIO, render_row,
 *         glyph_source), DEVBUS_ERR_DEVICE (connect() selhal; tabulky
 *         beze změny).
 * @pre Emu vlákno mezi instrukcemi, nebo zastavená emulace (load snapshotu).
 * @note STATE_REV zvedá volající cesta (device_request, dbgapi, snapshot).
 */
int devbus_connect(int slot);

/**
 * @brief Odpojí zařízení: tabulky pryč -> hooks_changed() -> disconnect().
 * @param slot Slot z devbus_register().
 * @return DEVBUS_OK (i když už odpojené - pak bez hooks_changed()),
 *         DEVBUS_ERR_NOT_FOUND.
 * @pre Jako devbus_connect().
 */
int devbus_disconnect(int slot);

/**
 * @brief Najde slot podle id.
 * @param id Id zařízení (smí být NULL).
 * @return Slot (>= 0), nebo DEVBUS_ERR_NOT_FOUND.
 * @note Libovolné vlákno po devbus_start(); během registrace jen emu vlákno.
 */
int devbus_find(const char *id);

/** @brief Počet registrovaných zařízení (sloty 0 .. count - 1). */
unsigned devbus_count(void);

/**
 * @brief Deskriptor zařízení ve slotu.
 * @return Deskriptor, nebo NULL při neplatném slotu.
 */
const st_DEVBUS_DEVICE_DESC *devbus_desc(int slot);

/**
 * @brief Kontext zařízení ve slotu (z devbus_register()).
 * @return Kontext, nebo NULL při neplatném slotu.
 */
void *devbus_ctx(int slot);

/**
 * @brief Je zařízení připojené?
 * @return false i při neplatném slotu.
 * @note Atomické čtení: smí volat i UI bez zámku (např. katalog I/O).
 */
bool devbus_is_connected(int slot);

/** @brief Počet připojených zařízení (atomické čtení). */
unsigned devbus_connected_count(void);

/** @brief reset() všech připojených zařízení (mzarch_main_reset). */
void devbus_reset_all(void);

/**
 * @brief frame_done() připojených zařízení, která ho mají.
 * Bez takového zařízení jedno čtení čítače.
 */
void devbus_frame_done(void);

/** @brief rom_changed() připojených zařízení; bez inicializace okamžitý návrat. */
void devbus_rom_changed(void);

/**
 * @brief after_load() připojených zařízení po načtení celého snapshotu.
 * Bez inicializace okamžitý návrat. Volá snapshot_mgr před plným
 * překreslením obrazu.
 */
void devbus_after_load(void);

/* ------------------------------------------------------------------------- */
/*                              Volby (API)                                  */
/* ------------------------------------------------------------------------- */

/**
 * @brief Aktuální hodnota volby.
 * @return Hodnota, nebo 0 při neplatném slotu / indexu.
 * @note Emu vlákno, nebo UI pod device_state_lock().
 */
unsigned devbus_option_get(int slot, unsigned opt);

/**
 * @brief Nastaví volbu.
 *
 * Ověří hodnotu podle typu, uloží ji (INI ji uloží při ukončení). U volby
 * DEVBUS_APPLY_LIVE připojeného zařízení zavolá option_changed() (jen při
 * skutečné změně hodnoty).
 *
 * @return DEVBUS_OK, DEVBUS_ERR_NOT_FOUND (slot, index), DEVBUS_ERR_INVALID (hodnota).
 * @pre Emu vlákno (zásah device_request, dbgapi).
 */
int devbus_option_set(int slot, unsigned opt, unsigned value);

/**
 * @brief Najde volbu podle klíče.
 * @return Index volby, nebo DEVBUS_ERR_NOT_FOUND.
 */
int devbus_option_find(int slot, const char *key);

/**
 * @brief Převede text na hodnotu volby ("0"/"1"/"true"/"false", klíčové slovo, číslo).
 * @param slot Slot.
 * @param opt  Index volby.
 * @param text Text (nesmí být NULL).
 * @param out  Výstup hodnoty.
 * @return true = text je platná hodnota (*out zapsán).
 */
bool devbus_option_parse(int slot, unsigned opt, const char *text, unsigned *out);

/**
 * @brief Textová podoba hodnoty volby (klíčové slovo jménem, BOOL "0"/"1", číslo).
 * @param buf  Výstup (nejméně 16 B).
 * @param size Velikost @p buf.
 * @return @p buf, nebo "" při neplatném slotu / indexu.
 */
const char *devbus_option_format(int slot, unsigned opt, unsigned value, char *buf, size_t size);

/**
 * @brief Najde volbu zařízení podle sekce a klíče INI.
 * @param module  Název sekce INI (porovnání bez ohledu na velikost písmen, jako cfgfile).
 * @param element Klíč (porovnání bez ohledu na velikost písmen).
 * @param opt_out Výstup indexu volby (smí být NULL); pro "connected" se
 *                nezapíše.
 * @return Slot (>= 0), když jde o volbu zařízení; DEVBUS_ERR_INVALID, když
 *         jde o rezervovaný klíč "connected" (mění ho jen periph_*);
 *         DEVBUS_ERR_NOT_FOUND jinak.
 * @note Čte jen neměnný registr; libovolné vlákno po devbus_start().
 */
int devbus_option_key(const char *module, const char *element, unsigned *opt_out);

/* ------------------------------------------------------------------------- */
/*                                  MMIO                                     */
/* ------------------------------------------------------------------------- */

/**
 * @brief Změní stavy mapy, ve kterých MMIO rozsah reaguje (volba za běhu).
 * @param slot      Slot.
 * @param range_idx Index rozsahu v deskriptoru.
 * @param when      Maska DEVBUS_MMIO_MAPPED | DEVBUS_MMIO_DRAM (0 = vypnuto).
 * @return DEVBUS_OK, DEVBUS_ERR_NOT_FOUND, DEVBUS_ERR_INVALID (maska nebo
 *         rozsah mimo okno stavu).
 * @post Volá hooks_changed(), když se tím mění potřeba obálky zápisu.
 * @pre Emu vlákno.
 */
int devbus_mmio_set_when(int slot, unsigned range_idx, unsigned when);

/**
 * @brief Aktuální maska stavů MMIO rozsahu.
 * @return Maska, nebo 0 při neplatném slotu / indexu.
 */
unsigned devbus_mmio_get_when(int slot, unsigned range_idx);

/**
 * @brief Rozešle pozorovaný zápis aktivním MMIO rozsahům.
 *
 * Volá ho obálka zápisu adaptéru po zápisu do desky. Rozsah reaguje, když
 * adresa leží v rozsahu a stav mapy z @p flags je v jeho masce. V CPU cestě
 * (DEVBUS_ACC_CPU) zavolá před prvním handlerem st_DEVBUS_ARCH_OPS::mmio_sync.
 * Při DEVBUS_ACC_DEBUGGER volá handlery uvnitř
 * devbus_debugger_access_begin() / devbus_debugger_access_end()
 * (devbus_cpu_wait() se ignoruje).
 *
 * @param addr  Adresa zápisu.
 * @param value Zapsaný bajt.
 * @param flags Stav mapy | DEVBUS_ACC_*.
 * @pre Emu vlákno.
 */
void devbus_mmio_dispatch(uint16_t addr, uint8_t value, unsigned flags);

/**
 * @brief Patří adresa MMIO rozsahu některého připojeného zařízení (bez ohledu na masku stavů)?
 * @note Pro sledování v debuggeru (okno I/O, Event Viewer); lineární průchod.
 */
bool devbus_mmio_claims(uint16_t addr);

/**
 * @brief Složí hodnotu čtení MMIO adresy z desky a aktivních rozsahů s budičem.
 *
 * Volá ho obálka čtení paměti adaptéru (jen s g_devbus_hooks.mmio_read) po
 * čtení desky. Rozsah přispívá, když adresa leží v rozsahu, stav mapy
 * z @p flags je v jeho masce a má read. Deska je první příspěvek
 * (TRISTATE, budí jen při @p board_driven). Nebuzené bity doplní
 * devbus_idle_byte(); kolize podle politiky ohlásí adaptéru.
 *
 * @param addr         Adresa.
 * @param board_value  Hodnota, kterou vrátila deska.
 * @param board_driven true = deska adresu dekóduje (st_DEVBUS_ARCH_OPS::mmio_board_driven).
 * @param flags        Stav mapy | DEVBUS_ACC_*.
 * @param driven_out   Výstup sjednocení buzených bitů (smí být NULL).
 * @return Bajt pro CPU.
 * @pre Emu vlákno.
 */
uint8_t devbus_mmio_read_resolve(uint16_t addr, uint8_t board_value, bool board_driven,
                                 unsigned flags, uint8_t *driven_out);

/**
 * @brief Čtení MMIO adresy bez vedlejších efektů (peek rozsahů, bez události kolize).
 *
 * @param addr         Adresa.
 * @param board_value  Hodnota desky bez vedlejších efektů.
 * @param board_driven true = deska adresu dekóduje.
 * @param flags        Stav mapy (DEVBUS_MMIO_*).
 * @param value        Výstup hodnoty (nesmí být NULL).
 * @param driven       Výstup buzených bitů (smí být NULL).
 * @return true = aspoň jeden aktivní rozsah s budičem adresu kryje.
 */
bool devbus_mmio_peek(uint16_t addr, uint8_t board_value, bool board_driven, unsigned flags,
                      uint8_t *value, uint8_t *driven);

/* ------------------------------------------------------------------------- */
/*                                  Porty                                    */
/* ------------------------------------------------------------------------- */

/**
 * @brief Složí hodnotu IN z desky a všech vlastníků portu (rezoluce čtení).
 *
 * Volá ho obálka portového callbacku adaptéru po statickém switchi. Každý
 * vlastník s read dostane předvyplněnou masku své deklarace a vrátí
 * hodnotu; jádro příspěvky složí (devbus_resolve()) s hodnotou nebuzené
 * sběrnice devbus_idle_byte() a politikou devbus_conflict_policy().
 * Kolize zvýší čítač portu, uloží poslední kolizi a zavolá
 * st_DEVBUS_ARCH_OPS::bus_conflict.
 *
 * @param port         Adresa portu (dekód podle dolního bajtu).
 * @param board_value  Hodnota ze statického switche.
 * @param board_driven true = statický switch port obsloužil (deska budí).
 * @param driven_out   Výstup sjednocení buzených bitů; 0 = nikdo neodpověděl
 *                     (volající značí UNCONNECTED). Smí být NULL.
 * @return Bajt pro CPU.
 * @pre Emu vlákno, port má aspoň jednoho vlastníka (g_devbus_ports[].count > 0)
 *      nebo board_driven; jinak vrátí idle.
 */
uint8_t devbus_port_read_resolve(uint16_t port, uint8_t board_value, bool board_driven,
                                 uint8_t *driven_out);

/**
 * @brief Rozešle OUT všem vlastníkům portu v pořadí připojení (broadcast).
 *
 * Vlastník bez write se přeskočí; vlastníci s drive NONE zápis dostávají
 * také (snoop). Statický switch volá adaptér sám před touto funkcí.
 *
 * @param port  Adresa portu.
 * @param value Zapsaný bajt.
 * @pre Emu vlákno.
 */
void devbus_port_write_all(uint16_t port, uint8_t value);

/**
 * @brief Čtení portu zařízení bez vedlejšího efektu (debugger, katalog).
 *
 * Totéž co devbus_port_read_resolve() s peek handlery a bez desky: vlastník
 * bez peek nepřispívá, nebuzené bity doplní devbus_idle_byte(), kolize se
 * nehlásí ani nepočítá.
 *
 * @param port Adresa portu (dekód podle dolního bajtu).
 * @param out  Výstup hodnoty.
 * @return true = port patří aspoň jednomu připojenému zařízení (*out zapsán);
 *         false = volající použije katalog nebo latch sběrnice.
 */
bool devbus_port_peek(uint16_t port, uint8_t *out);

/**
 * @brief Jako devbus_port_peek(), navíc vrátí masku buzených bitů (Bus Map).
 * @param port   Adresa portu.
 * @param value  Výstup hodnoty (nesmí být NULL).
 * @param driven Výstup buzených bitů (smí být NULL); 0 = jen idle.
 * @return true = port má připojeného vlastníka.
 */
bool devbus_port_peek_ex(uint16_t port, uint8_t *value, uint8_t *driven);

/**
 * @brief Čítač kolizí čtení portu od startu nebo od devbus_conflict_hits_reset().
 * @param port_lsb Dolní bajt adresy.
 * @return Počet čtení, při kterých rezoluce ohlásila kolizi (ladicí stav, mimo snapshot).
 */
uint32_t devbus_port_conflict_hits(uint8_t port_lsb);

/**
 * @brief Čítač kolizí čtení MMIO adresy v okně 0E000h-0E0FFh.
 * @param addr Adresa (mimo okno vrací 0).
 * @return Počet čtení s kolizí (ladicí stav, mimo snapshot).
 */
uint32_t devbus_mmio_conflict_hits(uint16_t addr);

/** @brief Vynuluje čítače kolizí všech portů i MMIO a poslední kolizi. Emu vlákno. */
void devbus_conflict_hits_reset(void);

/**
 * @brief Poslední ohlášená kolize čtení.
 * @return Popis, nebo NULL, když od startu / resetu čítačů žádná nebyla.
 */
const st_DEVBUS_CONFLICT_INFO *devbus_last_conflict(void);

/* ------------------------------------------------------------------------- */
/*                 Konfigurace sběrnice (politika, nebuzená sběrnice)         */
/* ------------------------------------------------------------------------- */

/**
 * @brief Nastaví politiku kolize dvou budičů.
 *
 * Platí pro další připojení (REFUSE) a pro každé další čtení (AND /
 * FIRST). Konfigurace, ne stav stroje: mimo snapshot a hash; do záznamu
 * vstupů (.mzr) se ukládá jako metadata.
 *
 * @pre Emu vlákno (INI při startu, settings_set), nebo test.
 */
void devbus_set_conflict_policy(en_DEVBUS_CONFLICT policy);

/** @brief Aktuální politika kolize (výchozí REFUSE). */
en_DEVBUS_CONFLICT devbus_conflict_policy(void);

/**
 * @brief Nastaví model nebuzené sběrnice.
 *
 * Po devbus_start() změna režimu přepočítá háčky (hooks_changed): s CONST
 * je obálka portů nainstalovaná i bez zařízení, aby konstantu dostaly
 * i porty, které nikdo nedekóduje (v buildu s debuggerem; bez něj jen
 * porty zařízení).
 *
 * @param mode  LATCH (regDBUS_latch platformy) nebo CONST.
 * @param value Hodnota pro CONST (u LATCH se jen uloží).
 * @pre Jako devbus_set_conflict_policy().
 */
void devbus_set_bus_idle(en_DEVBUS_IDLE mode, uint8_t value);

/** @brief Aktuální model nebuzené sběrnice (výchozí LATCH). */
en_DEVBUS_IDLE devbus_bus_idle(void);

/** @brief Hodnota pro DEVBUS_IDLE_CONST (výchozí 0FFh). */
uint8_t devbus_bus_idle_value(void);

/**
 * @brief Aktuální hodnota nebuzených bitů: latch platformy, nebo konstanta.
 * @return Bajt; bez adaptéru s bus_latch v režimu LATCH 0.
 * @pre Emu vlákno (čte regDBUS_latch).
 */
uint8_t devbus_idle_byte(void);

/**
 * @brief Nastaví prvek sekce INI [DEVBUS] z textu (settings_set, test).
 *
 * Klíče: "conflict" (refuse | and | first), "bus_idle" (latch | const),
 * "bus_idle_value" (0-255, číslo s prefixem 0x nebo bez). Zapíše hodnotu
 * do jádra i do elementu INI, aby settings_get a uložení INI viděly totéž.
 *
 * @param key   Klíč prvku (bez ohledu na velikost písmen).
 * @param text  Nová hodnota.
 * @return DEVBUS_OK; DEVBUS_ERR_NOT_FOUND (neznámý klíč);
 *         DEVBUS_ERR_INVALID (hodnota); DEVBUS_ERR_UNSUPPORTED (devbus bez inicializace).
 * @pre Emu vlákno.
 */
int devbus_cfg_set_core(const char *key, const char *text);

/**
 * @brief Je sekce INI @p module sekce jádra devbus ([DEVBUS])?
 * @param module Název sekce (bez ohledu na velikost písmen, smí být NULL).
 * @return true = ano (prvky nastavuje devbus_cfg_set_core()).
 */
bool devbus_cfg_is_core_section(const char *module);

/** @brief Název sekce INI jádra devbus. */
#define DEVBUS_CORE_INI_SECTION "DEVBUS"

/* ------------------------------------------------------------------------- */
/*                             WAIT, čas, obraz                              */
/* ------------------------------------------------------------------------- */

/**
 * @brief Prodlouží aktuální cyklus CPU o @p tstates.
 *
 * Jen z portového handleru nebo MMIO handleru s DEVBUS_ACC_CPU. Adaptér
 * MZ-700: z80_add_wait_states() + saturovaná
 * g_mzarch_main.instruction_wait_tstates.
 *
 * Během přístupu debuggeru (devbus_access_is_debugger() = true) nic
 * neudělá: přístup debuggeru neběží v cyklu CPU a WAIT by se přičetl
 * následující instrukci laděného programu.
 */
void devbus_cpu_wait(unsigned tstates);

/**
 * @brief Začátek přístupu debuggeru k portu nebo MMIO zařízení.
 *
 * Volá ho debugger kolem portového callbacku volaného mimo instrukci CPU
 * (MCP io_read / io_write, port[N]! v breakpointu) a devbus_mmio_dispatch()
 * při DEVBUS_ACC_DEBUGGER. Do párového devbus_debugger_access_end()
 * devbus_cpu_wait() nic nedělá. Vnořitelné (počítadlo).
 *
 * @pre Emu vlákno (bez zámku a atomik).
 * @post devbus_access_is_debugger() vrací true.
 */
void devbus_debugger_access_begin(void);

/**
 * @brief Konec přístupu debuggeru (pár k devbus_debugger_access_begin()).
 *
 * @pre Emu vlákno; předchozí devbus_debugger_access_begin() bez páru.
 *      Nepárové volání (počítadlo 0) se ignoruje.
 * @post Po posledním vnořeném páru devbus_access_is_debugger() vrací false.
 */
void devbus_debugger_access_end(void);

/**
 * @brief Běží právě přístup debuggeru (uvnitř devbus_debugger_access_begin())?
 * @return true = handler volá debugger, ne instrukce CPU.
 * @pre Emu vlákno.
 */
bool devbus_access_is_debugger(void);

/** @brief Čas emulace v taktech GDG od startu (snímky * takty snímku + takty snímku). */
uint64_t devbus_time_ticks(void);

/** @brief Vyžádá překreslení obrazu (MZ-700: screen_changes = SCRSTS_THIS_IS_CHANGED). Emu vlákno. */
void devbus_video_invalidate(void);

/* ------------------------------------------------------------------------- */
/*                         Regiony a katalog I/O                             */
/* ------------------------------------------------------------------------- */

/**
 * @brief Region paměti zařízení.
 * @param slot Slot.
 * @param idx  Index regionu v deskriptoru.
 * @return Popis regionu, nebo NULL.
 */
const st_DEVBUS_REGION *devbus_region(int slot, unsigned idx);

/**
 * @brief Celkový počet položek katalogu I/O všech registrovaných zařízení.
 * @note Registr je po devbus_start() neměnný, počet se nemění.
 */
size_t devbus_io_catalog_total(void);

/**
 * @brief Položka katalogu I/O zařízení podle souhrnného indexu.
 * @param i        0 .. devbus_io_catalog_total() - 1.
 * @param slot_out Výstup slotu vlastníka (smí být NULL).
 * @return Položka, nebo NULL při indexu mimo rozsah.
 */
const st_IO_PORT_DESC *devbus_io_catalog_at(size_t i, int *slot_out);

/* ------------------------------------------------------------------------- */
/*                   Sekundární video výstup (druhý monitor)                 */
/* ------------------------------------------------------------------------- */

/**
 * @brief Popis sekundárního výstupu; pixely INDEX8 do vlastní palety.
 * @invariant id odpovídá [a-z][a-z0-9_]{0,14}; width, height, palette_size > 0;
 *            palette má palette_size položek.
 * @note Vlastnictví: statická data zařízení.
 */
typedef struct st_DEVBUS_VOUT_DESC {
    const char *id;           /**< Např. "kp80"; klíč pro UI a MCP. */
    const char *title;        /**< Anglický msgid titulku okna. */
    uint16_t width;           /**< Šířka v bodech. */
    uint16_t height;          /**< Výška v bodech. */
    float pixel_aspect;       /**< Poměr stran bodu pro zobrazení (šířka / výška). */
    const uint32_t *palette;  /**< Barvy RGBA (0xRRGGBBAA), palette_size položek. */
    uint16_t palette_size;    /**< Počet barev. */
} st_DEVBUS_VOUT_DESC;

/** @brief Sekundární výstup (neprůhledný; vlastní ho devbus, žije do devbus_exit()). */
typedef struct st_DEVBUS_VOUT st_DEVBUS_VOUT;

/**
 * @brief Založí sekundární výstup zařízení.
 * @param slot Slot zařízení (v init() ho vrací devbus_find(desc->id)).
 * @param d    Popis (statický).
 * @return Výstup, nebo NULL (neplatný popis, slot, plno).
 * @pre Emu vlákno v init() zařízení (před devbus_start()).
 * @post Všechny tři buffery jsou vynulované (index 0).
 */
st_DEVBUS_VOUT *devbus_vout_create(int slot, const st_DEVBUS_VOUT_DESC *d);

/**
 * @brief Buffer, do kterého emu vlákno kreslí další snímek (width * height B).
 * @note Obsah = poslední předaný snímek (devbus_vout_present() ho zkopíruje),
 *       zařízení smí kreslit jen změny.
 */
uint8_t *devbus_vout_draw_buffer(st_DEVBUS_VOUT *o);

/**
 * @brief Předá hotový snímek čtenářům (emu vlákno).
 *
 * Trojitý buffer s atomickou výměnou: emu vlákno na čtenáře nikdy nečeká.
 */
void devbus_vout_present(st_DEVBUS_VOUT *o);

/**
 * @brief Zkopíruje poslední předaný snímek, je-li jiný než *io_seen.
 * @param o        Výstup.
 * @param dst      Cíl (nejméně width * height B).
 * @param dst_size Velikost @p dst.
 * @param io_seen  Vstup: pořadí naposledy viděného snímku; výstup: pořadí
 *                 zkopírovaného snímku (0 = zatím žádný).
 * @return true = zkopírován novější snímek.
 * @note Jeden čtenář na výstup (typicky okno GUI v UI vlákně); vlastní buffer
 *       čtenáře emu vlákno nepřepisuje. Emu vlákno čte nezávisle přes
 *       devbus_vout_read_last().
 */
bool devbus_vout_fetch(st_DEVBUS_VOUT *o, uint8_t *dst, size_t dst_size, uint32_t *io_seen);

/**
 * @brief Zkopíruje poslední předaný snímek pro čtenáře v emu vlákně.
 *
 * Druhý čtecí kanál vedle devbus_vout_fetch(): nemění výměnu bufferů, takže
 * čtenáři fetch() (okno GUI) nic neubere. Slouží např. MCP screenshotu
 * výstupu, který běží v emu vlákně (dbgapi).
 *
 * @param o        Výstup.
 * @param dst      Cíl (nejméně width * height B).
 * @param dst_size Velikost @p dst.
 * @param seq_out  Pořadí zkopírovaného snímku (smí být NULL).
 * @return true = zkopírováno; false = neplatný argument, malý cíl nebo zatím
 *         žádný předaný snímek (pak se @p dst ani @p seq_out nemění).
 * @pre Emu vlákno (stejné, které volá devbus_vout_present()), mimo kreslení
 *      zařízení.
 */
bool devbus_vout_read_last(const st_DEVBUS_VOUT *o, uint8_t *dst, size_t dst_size, uint32_t *seq_out);

/** @brief Počet sekundárních výstupů všech registrovaných zařízení. */
unsigned devbus_vout_count(void);

/** @brief Výstup podle indexu 0 .. devbus_vout_count() - 1, jinak NULL. */
st_DEVBUS_VOUT *devbus_vout_at(unsigned i);

/** @brief Popis výstupu. */
const st_DEVBUS_VOUT_DESC *devbus_vout_desc(const st_DEVBUS_VOUT *o);

/** @brief Slot zařízení, kterému výstup patří. */
int devbus_vout_slot(const st_DEVBUS_VOUT *o);

/* ------------------------------------------------------------------------- */
/*                    Snapshot - pomocníci pro zařízení                      */
/* ------------------------------------------------------------------------- */

/** @brief Zapíše XML soubor zařízení @p name (relativně k "devices/devbus/<id>/"). */
en_SNAPSHOT_RESULT devbus_snap_write_xml(st_DEVBUS_SNAP *s, const char *name, const char *xml);
/** @brief Zapíše binární soubor zařízení @p name. */
en_SNAPSHOT_RESULT devbus_snap_write_bin(st_DEVBUS_SNAP *s, const char *name, const void *d, size_t n);
/** @brief Přečte XML soubor zařízení; *out_xml uvolní volající přes g_free(). */
en_SNAPSHOT_RESULT devbus_snap_read_xml(st_DEVBUS_SNAP *s, const char *name, char **out_xml);
/** @brief Přečte binární soubor zařízení přesné velikosti @p n do @p d. */
en_SNAPSHOT_RESULT devbus_snap_read_bin_into(st_DEVBUS_SNAP *s, const char *name, void *d, size_t n);
/** @brief Existuje soubor zařízení @p name? */
bool devbus_snap_exists(st_DEVBUS_SNAP *s, const char *name);
/** @brief true = ukládá se jen pro hash stavu: vynechat pole, která nejsou stavem stroje. */
bool devbus_snap_for_hash(const st_DEVBUS_SNAP *s);

/**
 * @brief Zaregistruje komponentu snapshotu "devbus" (jen inicializovaný devbus).
 *
 * Volá snapshot_init(); bez inicializace nic nedělá (MZ-800, MZ-1500).
 * Komponenta je volitelná, priorita SNAPSHOT_PRIORITY_DEVICE.
 */
void devbus_snap_register(void);

#ifdef __cplusplus
}
#endif

#endif /* DEVBUS_H */
