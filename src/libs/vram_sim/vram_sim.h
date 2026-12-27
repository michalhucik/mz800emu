/**
 * @file vram_sim.h
 * @brief Stateless simulátor MZ-800 VRAM přístupů (CPU R/W + pixel render).
 *
 * Modulární knihovna která zduplikuje chování emu modulů `mz800_vramctrl`
 * + `mz800_hwscroll` bez závislosti na globálním emu state. Umožňuje:
 *
 *  - Memory Browser CPU R/W view (Live, banking-off, override) - simulace
 *    "co by CPU dostalo / co by zapsalo" do VRAM bez nutnosti reálně
 *    spustit MEM operaci na emu CPU.
 *  - VRAM Viewer (budoucí mutant) - pixel extraction z plane dat pro canvas
 *    rendering nezávisle na běžícím emu.
 *
 * Lib je arch-independent v rámci public API - žádné `g_vramctrl`, `g_gdg`,
 * `g_hwscroll`. Vše bere přes `st_VRAM_SIM_STATE` snapshot. Adapter funkce
 * `vram_sim_capture_from_emu()` je v `vram_sim.c` a kompiluje se pouze
 * pro MZARCH=800 build.
 *
 * Hot path discipline: lib NESMÍ být volána z emu CPU/render hot path.
 * Je to off-cycle pomocná lib pro debuggery/browsery.
 *
 * Reference port:
 *  - `src/emulator/mzarch/mz800/gdg/mz800_vramctrl.c` (read/write per-mode)
 *  - `src/emulator/mzarch/mz800/gdg/mz800_hwscroll.h` (shift)
 *  - `src/emulator/mzarch/mz800/gdg/mz800_gdg.h` (DMD flag konstanty)
 *
 * Bit-for-bit identita: `vram_sim_cpu_read(state, addr)` MUSÍ vrátit
 * identický bajt jako `vramctrl_mz800_memop_read_byte(addr)` pokud `state`
 * odpovídá současnému emu state. Stejně tak `vram_sim_cpu_write()` musí
 * modifikovat plane data identicky jako `vramctrl_mz800_memop_write_byte()`.
 */

#ifndef VRAM_SIM_H
#define VRAM_SIM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------------------
 * Konstanty
 * ------------------------------------------------------------------------- */

/** Velikost jednoho VRAM plane v bajtech (8 KB). */
#define VRAM_SIM_PLANE_SIZE 0x2000

/** Počet plane (I, II, III, IV). */
#define VRAM_SIM_PLANE_COUNT 4

/** Maximální počet plane lokací které může jeden pixel vrátit (320@16). */
#define VRAM_SIM_MAX_PIXEL_LOCATIONS 4

/** Počet možných kódů bodu (nejvýš 4 bity). */
#define VRAM_SIM_CODE_COUNT 16

/** Největší šířka plátna v bodech (640x200). */
#define VRAM_SIM_CANVAS_MAX_W 640
/** Výška plátna v bodech. */
#define VRAM_SIM_CANVAS_H 200

/** Maska všech čtyř rovin pro vram_sim_render_codes(). */
#define VRAM_SIM_PLANE_MASK_ALL 0x0F

/* ---------------------------------------------------------------------------
 * Enumerace
 * ------------------------------------------------------------------------- */

/**
 * @brief Write Format Mode - jak se interpretuje WF_MODE z portu 0xCC.
 *
 * Hodnoty kopírují `WFR_MODE` enum v `mz800_vramctrl.h`. Sim používá vlastní
 * enum aby public API nezáviselo na emu hlavičkách (kromě adapteru).
 *
 * Mapování z RAW WF portu (vrchní 3 bity):
 *  - 000 (0) = SINGLE
 *  - 001 (1) = EXOR
 *  - 010 (2) = OR
 *  - 011 (3) = RESET
 *  - 10x (4) = REPLACE (bit 0 maskován při WM2=1)
 *  - 11x (6) = PSET    (bit 0 maskován při WM2=1)
 */
typedef enum {
    VRAM_SIM_WF_SINGLE  = 0, /**< přímý zápis hodnoty do vybrané plane */
    VRAM_SIM_WF_EXOR    = 1, /**< XOR hodnoty se současným obsahem */
    VRAM_SIM_WF_OR      = 2, /**< OR hodnoty se současným obsahem */
    VRAM_SIM_WF_RESET   = 3, /**< (~value) AND current = vynulování bitů */
    VRAM_SIM_WF_REPLACE = 4, /**< value do vybrané plane, 0 do ostatních dostupných */
    VRAM_SIM_WF_PSET    = 6  /**< value OR current ve vybrané, RESET v ostatních */
} en_VRAM_SIM_WF_MODE;

/**
 * @brief Dekódovaný video mód z DMD registru.
 *
 * Devět hodnot odpovídá DMD bitům 0-3 v 800 modu plus speciální MZ-700 mód
 * (bit 3 = 1). Hodnoty se používají jako index do dispatch tabulek.
 */
typedef enum {
    VRAM_SIM_MODE_320_4_A   = 0, /**< 320x200@4 banka A - plane I, II */
    VRAM_SIM_MODE_320_4_B   = 1, /**< 320x200@4 banka B - plane III, IV */
    VRAM_SIM_MODE_320_16    = 2, /**< 320x200@16 - plane I, II, III, IV */
    VRAM_SIM_MODE_320_UNDOC = 3, /**< DMD 0x03 - nedokumentovaný 320 mód */
    VRAM_SIM_MODE_640_2_A   = 4, /**< 640x200@2 banka A - plane I (sudé) + II (liché) */
    VRAM_SIM_MODE_640_2_B   = 5, /**< 640x200@2 banka B - plane III (sudé) + IV (liché) */
    VRAM_SIM_MODE_640_4     = 6, /**< 640x200@4 - I+III (sudé) + II+IV (liché) */
    VRAM_SIM_MODE_640_UNDOC = 7, /**< DMD 0x07 - nedokumentovaný 640 mód */
    VRAM_SIM_MODE_MZ700     = 8, /**< DMD bit 3 = 1 - MZ-700 charakterový mód */
    VRAM_SIM_MODE_COUNT          /**< počet hodnot (pro dispatch table size) */
} en_VRAM_SIM_MODE;

/* ---------------------------------------------------------------------------
 * Datové struktury
 * ------------------------------------------------------------------------- */

/**
 * @brief Snapshot stavu MZ-800 GDG/vramctrl/hwscroll pro stateless sim.
 *
 * Obsahuje vše potřebné pro simulaci CPU R/W přístupu do VRAM bez závislosti
 * na běžícím emu. Konzument (Memory Browser / VRAM Viewer) si state připraví:
 *  - kopií z aktuálního emu state přes `vram_sim_capture_from_emu()`
 *  - custom konstrukcí (override mode, snapshot z .mzs souboru, atd.)
 *
 * Invariant: `plane_data[i]` musí ukazovat na min `VRAM_SIM_PLANE_SIZE` bajtů
 * dat (nebo být NULL pro plane III/IV pokud `has_exvram == 0`). Pointer
 * lifetime je odpovědnost volajícího - musí být platný po celou dobu volání
 * sim funkcí.
 *
 * Pro write API musí být `plane_data_writable[i]` non-NULL pro každý plane
 * který má být zápisem ovlivněn. NULL znamená read-only - sim tichý skip.
 *
 * VBANK pozn.: WF a RF sdílejí latch bit 4 (`wfrf_vbank`). Pokud konzument
 * státu mění WF nebo RF, musí aktualizovat i `wfrf_vbank` aby reflektoval
 * poslední zápis (viz `vramctrl_mz800_set_wf_rf_reg` v emu kódu).
 */
typedef struct st_VRAM_SIM_STATE {
    /* --- GDG DMD register (port 0xCE) --- */
    uint8_t dmd;                /**< DMD bity 0-3: VBANK, HICOLOR, SCRW640, MZ700 */

    /* --- RF register (port 0xCD) dekódovaný --- */
    uint8_t rf_plane;           /**< bity 0-3: plane I-IV select */
    uint8_t rf_search;          /**< 0 = READ, 1 = SEARCH */

    /* --- WF register (port 0xCC) dekódovaný --- */
    uint8_t wf_plane;           /**< bity 0-3: plane I-IV select */
    uint8_t wf_mode;            /**< en_VRAM_SIM_WF_MODE hodnota */

    /* --- Sdílený VBANK latch (RF/WF bit 4) - CPU R/W banka --- */
    uint8_t wfrf_vbank;         /**< 0 = banka A (I/II), 1 = banka B (III/IV) */

    /* --- HW scroll (rozkódované hodnoty, jak je v emu st_HWSCROLL) --- */
    uint16_t hwscroll_sof;      /**< Scroll Offset - 10-bit << 3, max 0x1F40 */
    uint16_t hwscroll_sw;       /**< Scroll Width - 7-bit << 6 */
    uint16_t hwscroll_ssa;      /**< Scroll Start Addr - 7-bit << 6 */
    uint16_t hwscroll_sea;      /**< Scroll End Addr - 7-bit << 6 */
    uint8_t  hwscroll_enabled;  /**< 1 = scroll aktivní (precomputed dle podmínek) */

    /* --- Plane data pointery (4× 8 KB) --- */
    const uint8_t *plane_data[VRAM_SIM_PLANE_COUNT];   /**< [0]=I, [1]=II, [2]=III, [3]=IV */
    uint8_t       *plane_data_writable[VRAM_SIM_PLANE_COUNT]; /**< NULL = read-only */

    /* --- HW konfigurace --- */
    uint8_t has_exvram;         /**< 0 = plane III/IV nepřítomny (read = 0xFF, write ignored) */
} st_VRAM_SIM_STATE;

/**
 * @brief Inverze pixel → VRAM lokace.
 *
 * Vrací informaci kterou plane + offset + bit obsahuje zdroj pixelu. Pro
 * multi-plane módy (320@16, 320@4, 640@4) vrací více lokací.
 */
typedef struct st_VRAM_PIXEL_LOC {
    int plane_index;       /**< 0..3 = I..IV */
    uint16_t byte_offset;  /**< 0..0x1FFF (offset uvnitř plane) */
    uint8_t bit_in_byte;   /**< 0..7, LSB-first (bit 0 = nejlevější pixel) */
} st_VRAM_PIXEL_LOC;

/**
 * @brief Registry palety GDG potřebné k převodu kódu bodu na barvu.
 *
 * Nejsou součástí st_VRAM_SIM_STATE: přístup CPU ani kódy bodů na paletě
 * nezávisí a prohlížeč smí použít jinou paletu, než má stroj.
 */
typedef struct st_VRAM_SIM_PALETTE {
    uint8_t plt[4];  /**< Položky PLT0 až PLT3, barva IGRB 0..15 */
    uint8_t palgrp;  /**< Skupina palety PALGRP 0..3 (jen DMD 02h a 03h) */
} st_VRAM_SIM_PALETTE;

/* ---------------------------------------------------------------------------
 * Snapshot helpers
 * ------------------------------------------------------------------------- */

/**
 * @brief Vyplní state z aktuálního emu g_vramctrl/g_gdg/g_hwscroll/VRAM.
 *
 * Adapter funkce - kompiluje se pouze pro MZARCH=800 build (na 700/1500
 * není přítomna). Side-effect free, čte jen emu globals.
 *
 * @param[out] state Snapshot (vše naplněno).
 */
extern void vram_sim_capture_from_emu(st_VRAM_SIM_STATE *state);

/**
 * @brief Připojí pouze plane data pointery z emu (ne registry).
 *
 * Pro override view: konzument si zachová své vlastní DMD/RF/WF/scroll, ale
 * chce číst plane data z aktuálního emu (live data, ne snapshot).
 *
 * @param[in,out] state Existující state (jen plane_data[]/plane_data_writable[] se přepíše).
 */
extern void vram_sim_attach_emu_planes(st_VRAM_SIM_STATE *state);

/**
 * @brief Přepočítá `hwscroll_enabled` flag dle podmínek.
 *
 * Replika podmínek z `hwscroll_regs_changed()`:
 *  - SOF > 0
 *  - SSA <= 0x1E00
 *  - SEA >= 0x0140
 *  - SW > SOF
 *  - SEA > SSA
 *
 * Rovnost SW == SEA - SSA podmínkou není: na MZ-800 její porušení scroll
 * nevypne (mz800-knowledge hw/10c-hw-scroll.md, OPRAVA 2026-11-22).
 *
 * Volat po manuální změně SOF/SW/SSA/SEA v state.
 *
 * @param[in,out] state
 */
extern void vram_sim_recompute_hwscroll_enabled(st_VRAM_SIM_STATE *state);

/* ---------------------------------------------------------------------------
 * CPU R/W simulace
 * ------------------------------------------------------------------------- */

/**
 * @brief Simulace CPU read z VRAM - replika `vramctrl_mz800_memop_read_byte()`.
 *
 * Pro logické Z80 adresy 0x8000-0x9FFF (320 mode) nebo 0x8000-0xBFFF
 * (640 mode). Vrací bajt jako by CPU dostala podle aktuálního RF/DMD
 * dispatch + HW scroll. Side-effect free (nemodifikuje state).
 *
 * V MZ-700 modu (DMD bit 3 = 1) vrací 0xFF - sim 800-only.
 *
 * @param[in] state  Snapshot
 * @param[in] addr   Z80 adresa (nižších 14 bitů relevantních)
 * @return Bajt jak by CPU dostala
 */
extern uint8_t vram_sim_cpu_read(const st_VRAM_SIM_STATE *state, uint16_t addr);

/**
 * @brief Simulace CPU write do VRAM - replika `vramctrl_mz800_memop_write_byte()`.
 *
 * Modifikuje plane data podle WF_MODE (může zapsat do víc plane najednou
 * v REPLACE/PSET módech). Vyžaduje `state->plane_data_writable[]` non-NULL
 * pro každý plane který má být zapsán - jinak tichý skip toho plane.
 *
 * V MZ-700 modu (DMD bit 3 = 1) tichý no-op - sim 800-only.
 *
 * @param[in,out] state  Snapshot (plane data se modifikují)
 * @param[in]     addr   Z80 adresa
 * @param[in]     value  Bajt k zápisu (interpretace dle wf_mode)
 */
extern void vram_sim_cpu_write(st_VRAM_SIM_STATE *state, uint16_t addr, uint8_t value);

/* ---------------------------------------------------------------------------
 * Vykreslení: bod, bajty bodu, celé plátno, barvy
 * ------------------------------------------------------------------------- */

/**
 * @brief Vrátí kód bodu plátna (x, y): bity rovin, ze kterých GDG bod skládá.
 *
 * Platí pro HW scroll ze state (hwscroll_enabled = 0 = syrová VRAM). Rozsah
 * kódu podle režimu:
 *  - 320@4 A/B, 640@4: 0..3
 *  - 320@16: 0..15 (bit 0 = rovina I až bit 3 = rovina IV)
 *  - 640@2 A/B: 0..1
 *  - nedokumentovaný 03h: 0..15 jako 320@16, liší se jen převod na barvu
 *  - nedokumentovaný 07h: 0 nebo 3 (oba bity z téže roviny III / IV)
 *  - MZ-700: vrací -1
 *
 * Kód není barva; tu dá vram_sim_code_colors(). Bez alokací a vedlejších
 * efektů. Pro celé plátno použij vram_sim_render_codes(), je rychlejší.
 *
 * @param[in] state  Snapshot
 * @param[in] x      0..319 nebo 0..639 dle DMD SCRW640
 * @param[in] y      0..199
 * @return Kód 0..15, nebo -1 pokud (x,y) leží mimo plátno nebo jde o režim MZ-700
 */
extern int vram_sim_get_pixel_palette_index(const st_VRAM_SIM_STATE *state,
                                            int x, int y);

/**
 * @brief Inverze: canvas pozice (x, y) → seznam plane lokací.
 *
 * Pro "klikni na pixel v canvas → najdi bajt v Memory Browser hex view".
 * Vrací 1-4 lokace dle DMD modu (320@4: 2, 320@16 a 03h: 4, 640@2 a 07h: 1,
 * 640@4: 2) v pořadí bitů kódu od bitu 0. Offset je po HW scrollu ze state,
 * tedy skutečné místo v rovině.
 *
 * @param[in]  state           Snapshot
 * @param[in]  x, y            Canvas pozice
 * @param[out] out_locations   Pole min `VRAM_SIM_MAX_PIXEL_LOCATIONS` položek
 * @return Počet vyplněných položek (1-4), nebo 0 pokud out of range / nepodporovaný mód
 */
extern int vram_sim_locate_pixel(const st_VRAM_SIM_STATE *state,
                                 int x, int y,
                                 st_VRAM_PIXEL_LOC *out_locations);

/**
 * @brief Položka palety, ze které má kód bodu barvu.
 *
 * Režimy se 2 a 4 barvami jdou vždy přes paletu. V DMD 02h jde přes paletu jen
 * skupina kódů PALGRP (bity 3 a 2 kódu), jinak je barvou přímo kód. V DMD 03h
 * totéž, ale položku ve skupině určují znovu bity 3 a 2 (pravidlo emulátoru,
 * na stroji [neověřeno]).
 *
 * @param dmd    DMD 00h..07h.
 * @param palgrp Skupina palety 0..3.
 * @param code   Kód bodu 0..15.
 * @return Položka 0..3, nebo -1: barvou je přímo kód (nebo režim MZ-700).
 */
extern int vram_sim_code_palette_entry(uint8_t dmd, uint8_t palgrp, uint8_t code);

/**
 * @brief Tabulka barev IGRB pro všechny kódy bodu daného režimu.
 *
 * @param dmd      DMD 00h..07h (u režimu MZ-700 vrátí identitu).
 * @param palette  Paleta stroje, nebo vlastní paleta prohlížeče; nesmí být NULL.
 * @param out_igrb Výstup: barva 0..15 (bit 3 I, bit 2 G, bit 1 R, bit 0 B) pro kód 0..15.
 */
extern void vram_sim_code_colors(uint8_t dmd, const st_VRAM_SIM_PALETTE *palette,
                                 uint8_t out_igrb[VRAM_SIM_CODE_COUNT]);

/**
 * @brief Vykreslí celé plátno grafického režimu jako kódy bodů.
 *
 * Jeden bajt na bod v rozlišení režimu (320x200 nebo 640x200, viz
 * vram_sim_canvas_dimensions()). Kódy jsou stejné jako
 * z vram_sim_get_pixel_palette_index(); barvy dá vram_sim_code_colors().
 * Výsledek je ustálený obraz: změny registrů uprostřed snímku neukáže.
 *
 * @param state      Stav (DMD, scroll, roviny, has_exvram).
 * @param plane_mask Bity 0..3 = roviny I..IV; body z vypnuté roviny mají její
 *                   bit 0. Vše = VRAM_SIM_PLANE_MASK_ALL.
 * @param out        Cíl, aspoň výška * stride bajtů.
 * @param stride     Bajtů na řádek cíle, aspoň šířka plátna.
 * @return 1 = vykresleno, 0 = režim MZ-700 (cíl beze změny).
 */
extern int vram_sim_render_codes(const st_VRAM_SIM_STATE *state, uint8_t plane_mask,
                                 uint8_t *out, size_t stride);

/* ---------------------------------------------------------------------------
 * Metadata helpers
 * ------------------------------------------------------------------------- */

/**
 * @brief Dekódování DMD bajtu na enum video mód.
 *
 * Použije nižší 4 bity DMD. Bit 3 (MZ700) má přednost.
 *
 * @param[in] dmd Hodnota DMD registru (0x00..0xFF, jen low 4 bity relevantní)
 * @return en_VRAM_SIM_MODE hodnota
 */
extern en_VRAM_SIM_MODE vram_sim_decode_mode(uint8_t dmd);

/**
 * @brief Vrací jméno video režimu pro UI zobrazení.
 *
 * Texty anglicky pro `_()` lokalizaci ve volající UI vrstvě.
 *
 * @param[in] mode
 * @return Const string s názvem, nebo "Unknown" pro out-of-range
 */
extern const char *vram_sim_mode_name(en_VRAM_SIM_MODE mode);

/**
 * @brief Vrací počet bitů per pixel v daném režimu.
 *
 * @param[in] mode
 * @return 1, 2, 4, nebo 0 pro režim MZ-700
 */
extern int vram_sim_bits_per_pixel(en_VRAM_SIM_MODE mode);

/**
 * @brief Vrací canvas dimenze pro daný režim.
 *
 * @param[in]  mode
 * @param[out] out_width  320, 640 nebo 0 pro nepodporovaný mód
 * @param[out] out_height 200 nebo 0 pro nepodporovaný mód
 */
extern void vram_sim_canvas_dimensions(en_VRAM_SIM_MODE mode,
                                       int *out_width, int *out_height);

/**
 * @brief Bitmaska plane aktivních pro display render v aktuálním režimu.
 *
 * Bity 0-3 = plane I-IV. Liší se od `cpu_planes()` - display je řízen DMD,
 * CPU avlb je řízen DMD + WFRF_VBANK + SCRW640.
 *
 * @param[in] state
 * @return Bitmaska (např. 0x03 = plane I+II v 320@4 A)
 */
extern uint8_t vram_sim_display_planes(const st_VRAM_SIM_STATE *state);

/**
 * @brief Bitmaska plane dostupných pro CPU R/W (`avlb_plane` v emu kódu).
 *
 * Pravidla:
 *  - HICOLOR: všechny plane jsou dostupné (jinak žádné z bitu 1 efektu)
 *  - VBANK: doplní plane I+II (A) nebo III+IV (B)
 *  - SCRW640: výsledek AND s (I+III) - jen "lichá strana" pro sudý bajt
 *
 * @param[in] state
 * @return Bitmaska plane bits 0-3
 */
extern uint8_t vram_sim_cpu_planes(const st_VRAM_SIM_STATE *state);

/* ---------------------------------------------------------------------------
 * HW scroll API
 * ------------------------------------------------------------------------- */

/**
 * @brief Aplikuje HW scroll posun na fyzickou plane adresu.
 *
 * Replika `hwscroll_shift_addr()` bez globálního state. Pokud
 * `hwscroll_enabled == 0`, vrací `phy_offset` beze změny.
 *
 * Pro adresy mimo `[SSA, SEA)` vrací `phy_offset` beze změny.
 * Pro adresy uvnitř scroll area:
 *  - addr >= SEA - SOF: posun dolů (addr + SOF - SW)
 *  - jinak: posun nahoru (addr + SOF)
 *
 * Posunutá adresa přeteče v 13 bitech (výsledek `& 0x1FFF`) stejně jako
 * v `hwscroll_shift_addr()` emulátoru (HWSCRL_ADDR_MASK), takže je vždy
 * platný index do `plane_data[]`.
 *
 * @param[in] state
 * @param[in] phy_offset  Fyzický offset uvnitř plane (typicky 0..0x1FFF)
 * @return Posunutý offset
 */
extern uint16_t vram_sim_hwscroll_shift(const st_VRAM_SIM_STATE *state,
                                        uint16_t phy_offset);

/**
 * @brief Zjistí, zda se na adresu CPU přístupu (čtení i zápis) uplatní HW scroll.
 *
 * Replika `vramctrl_mz800_cpu_scroll_applies()`: GDG přičítá SOF k adrese CPU
 * přístupu jen tehdy, když B/A (`wfrf_vbank`) ukazuje na zobrazenou frame,
 * tj. `wfrf_vbank == (dmd & 0x01)`. V režimech s HICOLOR (DMD bit 1 = 1,
 * 320x200@16 a 640x200@4) se posun uplatní vždy. Přístup do nezobrazené frame
 * jde na neposunutou adresu. Zobrazení (pixel render) posouvá vždy, tato
 * podmínka se ho netýká.
 *
 * Funkce neřeší, zda je scroll vůbec aktivní (`hwscroll_enabled`) - to dělá
 * `vram_sim_hwscroll_shift()`.
 *
 * @param[in] state Stav simulátoru; nesmí být NULL.
 * @return 1 = adresu přepočítat přes `vram_sim_hwscroll_shift()`, 0 = beze změny.
 */
extern int vram_sim_cpu_hwscroll_applies(const st_VRAM_SIM_STATE *state);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* VRAM_SIM_H */
