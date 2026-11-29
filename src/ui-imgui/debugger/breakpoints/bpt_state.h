/**
 * @file   bpt_state.h
 * @brief  Stav UI okna Breakpoints a editoru breakpointu.
 *
 * Sdílený stav všech modulů UI breakpointů (okno, strom, editor). Struktury
 * jsou prostá data (nuluje je memset v bpt_state_init(), kterou volá i jádro
 * debuggeru v C), nesmí proto nést typy C++.
 *
 * @par Vlákna
 * Jen UI vlákno. Výjimka: `last_triggered_id` a `scroll_to_last_triggered`
 * nastavuje dispatcher zpráv dbgapi, který běží také v UI vlákně.
 *
 * ----------------------------- License -------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * ---------------------------------------------------------------------------
 */

#ifndef BPT_STATE_H
#define BPT_STATE_H

#include <stdint.h>
#include <stdbool.h>

/* breakpoints.h pulluje <glib.h> uvnitř svého extern "C" bloku (= legacy
 * vzor v jádře emulátoru). Aby bylo včas C++ definováno glib bez C linkage
 * pro template-y v gwin32.h, includujeme glib zde jako první (v C++ kontextu
 * mimo extern "C"). Header guard zajistí, že další include uvnitř extern "C"
 * bude no-op. Stejný vzor používá bpt_edit_panel.cpp. */
#ifdef __cplusplus
#include <glib.h>
#endif

/* Public typy: en_BPT_TYPE, en_BP_ZONE, en_BP_EVENT. Hlavičky obě obsahují
 * vlastní extern "C" guard. */
#include "emulator/debugger/breakpoints.h"
#include "emulator/debugger/bp_event.h"


/** @brief Velikost bufferu textu podmínky v editoru (včetně ukončovací nuly). */
#define BPT_EDIT_EXPR_BUFLEN     1024
/** @brief Velikost bufferu textu akce v editoru (včetně ukončovací nuly). */
#define BPT_EDIT_ACTION_BUFLEN   2048
/** @brief Velikost bufferu chybové hlášky editoru (včetně ukončovací nuly). */
#define BPT_EDIT_ERR_BUFLEN      256
/** @brief Největší délka jména události HW_EVENT (včetně ukončovací nuly). */
#define BPT_EDIT_EVENT_NAME_LEN  64


/** @brief Druh položky okna Breakpoints. */
typedef enum {
    BPT_ITEM_GROUP, /**< Skupina breakpointů (st_BPTGROUP). */
    BPT_ITEM_EVENT  /**< Breakpoint (st_BPT). */
} BptItemType;


/**
 * @brief Režim akce v editoru.
 *
 * Jen stav UI, neukládá se. Při uložení se přeloží na text akce:
 * STOP = bez akce (breakpoint zastaví emulátor), LOG_ONLY = vygenerované
 * `log "BP <jméno>"; continue`, CUSTOM = text z pole. Při otevření se
 * režim pozná z textu akce (bpt_edit_detect_action_mode()).
 */
typedef enum {
    BPT_ACTION_MODE_STOP = 0, /**< Bez akce: breakpoint zastaví emulátor. */
    BPT_ACTION_MODE_LOG_ONLY, /**< Vygenerovaný záznam do logu a pokračování. */
    BPT_ACTION_MODE_CUSTOM    /**< Vlastní skript akce. */
} BptActionMode;


/** @brief Položka přenášená tahem myši ve stromu (payload "BPT_ITEM"). */
typedef struct BptTreeItem {
    BptItemType type; /**< Druh položky. */
    int id;           /**< ID skupiny nebo breakpointu. */
    int parent;       /**< ID nadřazené skupiny, nebo -1. */
} BptTreeItem;


/**
 * @brief Stav editoru breakpointu a skupiny (jedno nemodální okno, jedna instance).
 *
 * Pole `wc_*` jsou pracovní kopie: plní se z g_breakpoints při otevření
 * a do jádra se zapisují jedním příkazem dbgapi při OK. Hex hodnoty jsou
 * čísla (pole ui_hex_field_prefixed()); hodnoty polí, která současný typ
 * breakpointu neukazuje, se drží a zapisují dál, aby přepnutí typu tam
 * a zpět nic nesmazalo.
 *
 * Invarianty: `edit_id` je -1 pro novou položku; `dirty` je true právě
 * tehdy, když pracovní kopie obsahuje změnu, která není zapsaná v jádře
 * (i po uložení, které skončilo chybou rozboru podmínky nebo akce);
 * `wc_name` je vždy jméno zadané uživatelem (automatické jméno se do něj
 * nepřepisuje).
 */
typedef struct BptEditPanelState {
    bool visible;                   /**< Okno editoru je vidět. */
    BptItemType type;               /**< Upravuje se skupina, nebo breakpoint. */
    int edit_id;                    /**< ID upravované položky, -1 = nová. */
    bool dirty;                     /**< Pracovní kopie má neuložené změny. */
    bool initialized_for_id;        /**< Pracovní kopie je naplněná pro `initialized_for_id_value`. */
    int initialized_for_id_value;   /**< ID, pro které je pracovní kopie naplněná. */

    /* společné skupině i breakpointu */
    bool wc_enabled;                /**< Povoleno. */
    bool wc_auto_name;              /**< Automatické jméno (jen breakpoint). */
    char wc_name[128];              /**< Jméno zadané uživatelem. */
    unsigned wc_addr;               /**< Adresa (PC_EXEC, MEM_R, MEM_W), 0 až 0xFFFF. */
    int wc_parent_group_id;         /**< Nadřazená skupina breakpointu (-1 = kořen). */
    float wc_fg_color[3];           /**< Barva textu, složky 0 až 1. */
    float wc_bg_color[3];           /**< Barva podkladu, složky 0 až 1. */

    /* co breakpoint spouští */
    en_BPT_TYPE wc_type;                  /**< Typ breakpointu. */
    unsigned wc_addr_end;                 /**< Konec rozsahu adres (režim RANGE). */
    en_BP_ZONE wc_zone;                   /**< Zóna paměti (PC_EXEC, MEM_R, MEM_W). */
    unsigned wc_bank_id;                  /**< Banka pro zónu MMEXT_BANK, 0 až 0xFF. */
    unsigned wc_port;                     /**< Port (IORQ_R, IORQ_W), 0 až 0xFFFF. */
    en_BP_EVENT wc_event;                 /**< Událost (HW_EVENT). */
    char wc_event_param[8];               /**< Parametr události (číslo řádku rastru) desítkově; prázdný = nezadán. */
    en_BP_EVENT_TRIGGER wc_event_trigger; /**< Podmínka spuštění u událostí druhu signál. */
    unsigned wc_sp_threshold;             /**< Práh SP, v režimu okna dolní mez. */
    char wc_expr[BPT_EDIT_EXPR_BUFLEN];      /**< Text podmínky. */
    char wc_action[BPT_EDIT_ACTION_BUFLEN];  /**< Text akce (režim CUSTOM; v LOG_ONLY poslední vygenerovaný). */
    char wc_expr_err[BPT_EDIT_ERR_BUFLEN];   /**< Chyba rozboru podmínky z posledního OK (prázdná = bez chyby). */
    char wc_action_err[BPT_EDIT_ERR_BUFLEN]; /**< Chyba rozboru akce z posledního OK. */
    bool wc_expr_validated;         /**< `wc_expr_err` platí pro současný text podmínky. */
    bool wc_action_validated;       /**< `wc_action_err` platí pro současný text akce. */
    uint32_t wc_hit_count;          /**< Spustit při N-tém průchodu (0 = při každém). */
    uint32_t wc_skip_count;         /**< Přeskočit prvních N průchodů. */
    bool wc_edge_triggered;         /**< Spouštět jen při přechodu podmínky z nepravdy na pravdu. */

    BptActionMode wc_action_mode;   /**< Režim akce (jen UI). */

    /* režimy porovnání */
    en_BP_MATCH_MODE wc_addr_match_mode; /**< Režim porovnání adresy. */
    unsigned wc_addr_mask;               /**< Maska adresy (režim MASK). */
    en_BP_MATCH_MODE wc_port_match_mode; /**< Režim porovnání portu. */
    unsigned wc_port_end;                /**< Konec rozsahu portů. */
    unsigned wc_port_mask;               /**< Maska portu. */
    en_BP_PORT_MODE wc_port_mode;        /**< Port 8bitový, nebo 16bitový. */
    en_BP_MATCH_MODE wc_bank_match_mode; /**< Režim porovnání banky. */
    unsigned wc_bank_id_end;             /**< Konec rozsahu bank. */
    unsigned wc_bank_id_mask;            /**< Maska banky. */
    en_BP_ADDR_SPACE wc_bp_addr_space;   /**< Adresa jako adresa CPU, nebo posun v bance. */
    en_BP_SP_MODE wc_sp_mode;            /**< Práh SP, nebo okno SP. */
    unsigned wc_sp_upper;                /**< Horní mez okna SP. */

    /* IRQ: filtry IM 2 */
    bool wc_im2_vector_enabled;                /**< Filtr podle adresy vektoru IM 2 je zapnutý. */
    unsigned wc_im2_vector_addr;               /**< Adresa vektoru IM 2. */
    bool wc_im2_isr_enabled;                   /**< Filtr podle adresy obsluhy IM 2 je zapnutý. */
    unsigned wc_im2_isr_addr;                  /**< Adresa obsluhy IM 2. */
    en_BP_MATCH_MODE wc_im2_vector_match_mode; /**< Režim porovnání vektoru. */
    unsigned wc_im2_vector_addr_end;           /**< Konec rozsahu vektorů. */
    unsigned wc_im2_vector_mask;               /**< Maska vektoru. */
    en_BP_MATCH_MODE wc_im2_isr_match_mode;    /**< Režim porovnání adresy obsluhy. */
    unsigned wc_im2_isr_addr_end;              /**< Konec rozsahu adres obsluhy. */
    unsigned wc_im2_isr_mask;                  /**< Maska adresy obsluhy. */

    /* IRQ: režimy přerušení a maska RST */
    bool wc_im0_enabled;                 /**< Spouštět v IM 0. */
    bool wc_im1_enabled;                 /**< Spouštět v IM 1. */
    bool wc_im2_enabled;                 /**< Spouštět v IM 2. */
    uint8_t wc_im0_rst_mask;             /**< Maska instrukcí RST v IM 0 (0 = všechny). */

    uint8_t wc_irq_sig_source_mask;      /**< IRQ_SIG: maska zdrojů (en_BP_IRQ_SIG_SOURCE). */

    /* zkouška výrazu */
    char wc_test_expr[BPT_EDIT_EXPR_BUFLEN]; /**< Výraz ke zkoušce. */
    char wc_test_result[384];                /**< Výsledek zkoušky nebo chyba (256 znaků chyby + předpona). */
    bool wc_test_failed;                     /**< `wc_test_result` je chyba. */

    char apply_error[BPT_EDIT_ERR_BUFLEN];   /**< Chyba posledního uložení (přeložená; prázdná = žádná). */

    /* dotaz při otevření jiné položky s neuloženými změnami */
    bool show_discard_confirm;      /**< Dotaz "Discard changes?" je otevřený. */
    BptItemType pending_type;       /**< Druh položky, která čeká na otevření. */
    int pending_edit_id;            /**< ID položky, která čeká na otevření. */
    bool pending_prefill;           /**< Čekající položka je nový breakpoint s předvyplněním. */
    en_BPT_TYPE pending_prefill_type; /**< Typ předvyplněného breakpointu. */
    unsigned pending_prefill_value; /**< Port nebo adresa předvyplněného breakpointu. */

    bool show_close_confirm;        /**< Dotaz "Discard and close?" je otevřený. */
} BptEditPanelState;


/** @brief Počet typových pohledů s vlastním filtrem (EXEC, Memory, I/O, IRQ, Events, Misc). */
#define BPT_TAB_FILTER_COUNT 6
/** @brief Velikost bufferu textu filtru (včetně ukončovací nuly). */
#define BPT_TAB_FILTER_TEXT_LEN 128
/** @brief Hodnota `active_tab` pro pohled Groups (tabulka skupin). */
#define BPT_ACTIVE_TAB_GROUPS 7u

/**
 * @brief Stav okna Breakpoints.
 *
 * Invarianty: `selected_id` je -1, když není nic vybráno; `active_tab` je
 * 0 (All), 1 až 6 (typový pohled, en_BPT_TAB_FILTER + 1) nebo
 * BPT_ACTIVE_TAB_GROUPS.
 */
typedef struct BptUIState {
    bool initialized;           /**< Stav prošel bpt_state_init(). */

    char hex_input[7];          /**< Pole adresy rychlého přidání (nejvýš 6 hex znaků). */

    int selected_id;            /**< ID vybrané položky, nebo -1. */
    BptItemType selected_type;  /**< Druh vybrané položky. */

    BptEditPanelState edit_panel; /**< Editor breakpointu a skupiny. */

    bool opened_via_alt_b;      /**< Okno právě otevřela zkratka Alt+B (ten stisk ho nesmí hned zavřít). */

    bool request_expand_all;    /**< Rozbalit všechny skupiny stromu (spotřebuje se po vykreslení). */
    bool request_collapse_all;  /**< Sbalit všechny skupiny stromu. */

    bool open_context_menu;     /**< Otevřít nabídku stromu (odloženě, mimo zásobník ID řádku). */
    bool open_filtered_context; /**< Otevřít nabídku tabulky breakpointů. */
    bool open_groups_context;   /**< Otevřít nabídku tabulky skupin. */

    int last_triggered_id;          /**< ID naposledy zasaženého breakpointu, -1 = žádný. */
    bool scroll_to_last_triggered;  /**< Jednorázově: posunout seznam na naposledy zasažený breakpoint. */

    /**
     * Požadavek disassembleru "Show N Breakpoints at ... in BP List": okno
     * při dalším kreslení přepne na pohled EXEC, vloží adresu do filtru
     * a příznak vynuluje.
     */
    bool pending_filter_active;
    uint16_t pending_filter_addr;   /**< Adresa pro `pending_filter_active`. */

    char tab_filter_text[BPT_TAB_FILTER_COUNT][BPT_TAB_FILTER_TEXT_LEN]; /**< Text filtru typových pohledů (ukládá se do INI). */
    bool tab_filter_enabled_only[BPT_TAB_FILTER_COUNT];                  /**< "Enabled only" typových pohledů (ukládá se do INI). */

    unsigned active_tab;            /**< Zvolený pohled levého seznamu Type (ukládá se do INI). */

    /**
     * ID breakpointu, na který má seznam odrolovat (MCP Activity); 0 = žádný.
     * Spotřebuje ho řádek tabulky nebo stromu, který breakpoint kreslí.
     */
    int pending_focus_id;
} BptUIState;


/**
 * @brief Převede `active_tab` na index typového pohledu.
 * @param active_tab Hodnota BptUIState::active_tab.
 * @return 0 až 5 pro typový pohled, -1 pro All; pro Groups vrací 6 (mimo pole filtrů, volající ověří rozsah).
 */
#define BPT_ACTIVE_TAB_TO_FILTER(active_tab) \
    ( ( (active_tab) == 0 ) ? -1 : (int)( (active_tab) - 1 ) )

/** @brief Opačný převod k BPT_ACTIVE_TAB_TO_FILTER(): index typového pohledu nebo -1 na `active_tab`. */
#define BPT_FILTER_TO_ACTIVE_TAB(filter) \
    ( ( (filter) < 0 ) ? 0u : (unsigned)( (filter) + 1 ) )


/** @brief Stav okna Breakpoints a editoru (definuje bpt_window.cpp). */
extern BptUIState g_bpt_ui;


#endif /* BPT_STATE_H */
