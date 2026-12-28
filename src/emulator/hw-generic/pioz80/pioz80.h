/* 
 * File:   pioz80.h
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 3. července 2015, 21:28
 * 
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

#ifndef PIOZ80_H
#define PIOZ80_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#include "libs/cpu-z80/z80.h"
#include "mzarch/mzarch.h"


    /**
     * @brief Úroveň vstupu PA4 brány A obvodu Z80 PIO z výstupu OUT0 čítače 0 obvodu 8253.
     *
     * @param out Úroveň OUT0 (bit 0; vyšší bity se ignorují).
     * @return 0 nebo 1. Výraz bez vedlejších efektů, parametr se vyhodnotí jednou.
     *
     * - MZ-800 (a ostatní sestavení): PA4 = invertovaný OUT0 (signál /CTC0).
     * - MZ-1500: PA4 = OUT0 bez inverze. Zdroj: schéma MZ-1500 (servisní
     *   manuál, str. 216 a 218: OUT0 vede na signál INTT0 bez invertoru a ten
     *   na PA4; čtení z obrázku) a chování BASICu MZ-5Z001 (příkaz MUSIC čeká
     *   na přerušení s aktivní úrovní HIGH po doběhnutí čítače 0 v režimu 0).
     *   Změřeno na stroji 2026-11-30 (test 3, část A: PA4 sleduje OUT0
     *   čítače 0 bez inverze po nastavení i po doběhnutí režimu 0 a v režimu 3).
     *
     * Rozlišení platforem je překladové (MZARCH), ne za běhu.
     */
#if MZARCH == 1500
#define PIOZ80_PA4_FROM_CTC0_OUT(out) ( ( out ) & 0x01 )
#else
#define PIOZ80_PA4_FROM_CTC0_OUT(out) ( ~( out ) & 0x01 )
#endif

    /**
     * @brief 1 = vstup PA5 brány A obvodu Z80 PIO je výstup OUT2 čítače 2 obvodu 8253, 0 = VBLN.
     *
     * - MZ-800 (a ostatní sestavení): PA5 = VBLN (signál GDG, událost posílá
     *   obsluha snímku GDG).
     * - MZ-1500: PA5 = OUT2 čítače 2 bez inverze (signál INTT1; schéma MZ-1500,
     *   tištěné str. 216 a 218). Změřeno na stroji 2026-11-30 (program
     *   mz1500_meas3, test 3, části B, D a E: PA5 sleduje OUT2, ne VBLN ani HBLN).
     *   Událost posílá ctc8253 při změně OUT2; VBLN zůstává jen na 8255 PC7.
     *
     * Rozlišení platforem je překladové (MZARCH), ne za běhu.
     */
#if MZARCH == 1500
#define PIOZ80_PA5_IS_CTC2_OUT 1
#else
#define PIOZ80_PA5_IS_CTC2_OUT 0
#endif

    /**
     * @brief Úroveň vstupu PA5 brány A obvodu Z80 PIO (0 nebo 1).
     *
     * @return Při PIOZ80_PA5_IS_CTC2_OUT výstup OUT2 čítače 2 (CTC8253_OUT(2)),
     *         jinak signál VBLN (SIGNAL_GDG_VBLNK). Bez vedlejších efektů.
     * @pre Volající má v dosahu ctc8253.h (MZ-1500) nebo hlavičku GDG se
     *      SIGNAL_GDG_VBLNK (ostatní platformy).
     */
#if PIOZ80_PA5_IS_CTC2_OUT
#define PIOZ80_PA5_LEVEL() ( CTC8253_OUT ( 2 ) & 0x01 )
#else
#define PIOZ80_PA5_LEVEL() ( SIGNAL_GDG_VBLNK ? 1 : 0 )
#endif


    typedef enum en_PIOZ80_PORT_ID {
        PIOZ80_PORT_NONE = -1,
        PIOZ80_PORT_A = 0,
        PIOZ80_PORT_B = 1,
        PIOZ80_PORT_COUNT = 2
    } en_PIOZ80_PORT_ID;


    typedef enum en_PIOZ80_ADDRTYPE {
        PIOZ80_ADDRTYPE_CTRL = ( 0 << 1 ),
        PIOZ80_ADDRTYPE_DATA = ( 1 << 1 )
    } en_PIOZ80_ADDRTYPE;


    typedef enum en_PIOZ80_ADDR {
        PIOZ80_ADDR_CTRL_A = 0x00,
        PIOZ80_ADDR_CTRL_B = 0x01,
        PIOZ80_ADDR_DATA_A = 0x02,
        PIOZ80_ADDR_DATA_B = 0x03
    } en_PIOZ80_ADDR;

#define PIOZ80_PORT_ID_MASK     ( 1 << 0 )  // PORT_A, PORT_B
#define PIOZ80_ADDR_TYPE_MASK   ( 1 << 1 )  // CTRL / DATA


#define PIOZ80_CTRL_MASK     0x0f    // Dolni 4 bity urcuji vyznam kontrolniho slova
#define PIOZ80_CTRL_IVW_MASK 0x01    // podle 0. bitu identifikujeme IVW


#define PIOZ80_CTRL_IVW      0x00    // Interrupt Vector Word (jen 0. bit!)
#define PIOZ80_CTRL_MCW      0x0f    // Mode Control Word
#define PIOZ80_CTRL_ICW      0x07    // Interrupt Control Word
#define PIOZ80_CTRL_IDW      0x03    // Interrupt Disable Word


    typedef enum en_PIOZ80_PORT_MODE {
        PIOZ80_PORT_MODE0_OUTPUT = 0,
        PIOZ80_PORT_MODE1_INPUT,
        PIOZ80_PORT_MODE2_BIDIR, // obousmerny rezim podporuje pouze brana A
        PIOZ80_PORT_MODE3_USER,
    } en_PIOZ80_PORT_MODE;


    typedef enum en_PIOZ80_EXPECT {
        PIOZ80_CWSTATE_EXPECT_COMMAND = 0,
        PIOZ80_CWSTATE_EXPECT_IOMCW,
        PIOZ80_CWSTATE_EXPECT_INTMCW,
    } en_PIOZ80_EXPECT;


    // Posunuto o 4 bity dolu - ve skutecnosti v ICW 4. - 7. bit
#define PIOZ80_ICENA_BIT    ( 1 << 3 )
#define PIOZ80_ICFNC_BIT    ( 1 << 2 )
#define PIOZ80_ICLVL_BIT    ( 1 << 1 )
#define PIOZ80_ICMSK_BIT    ( 1 << 0 )


    typedef enum en_PIOZ80_ICENA {
        PIOZ80_ICENA_DISABLED = 0,
        PIOZ80_ICENA_ENABLED
    } en_PIOZ80_ICENA;


    typedef enum en_PIOZ80_ICFNC {
        PIOZ80_ICFNC_OR = 0,
        PIOZ80_ICFNC_AND
    } en_PIOZ80_ICFNC;


    typedef enum en_PIOZ80_ICLVL {
        PIOZ80_ICLVL_LOW = 0,
        PIOZ80_ICLVL_HIGH
    } en_PIOZ80_ICLVL;


#define PIOZ80_INTERRUPT_INT_BIT    ( 1 << 0 )
#define PIOZ80_INTERRUPT_IEO_BIT    ( 1 << 1 )


    /*
     * 0. bit je INT
     * 1. bit je IEO
     */
    typedef enum en_PIOZ80_INTERRUPT {
        // klidovy stav
        PIOZ80_INTERRUPT_NONE = 0x00,
        // minimalne jeden z portu je ve stavu PENDING && INTCTRL_ENABLED
        PIOZ80_INTERRUPT_PENDING = 0x03,
        // tohle neemulujeme - jsme v PENDING a na sbernici se objevilo RETI, tak na 4 CPU takty prejdeme do NEXTPRIO
        PIOZ80_INTERRUPT_NEXTPRIO = 0x01,
        // minimalne jeden z portu byl ve stavu PENDING && INTCTRL_ENABLED a CPU interrupt prijal
        PIOZ80_INTERRUPT_RECEIVED = 0x02
    } en_PIOZ80_INTERRUPT;

#define PIOZ80_PORT_INT_PENDING_BIT     ( 1 << 0 )
#define PIOZ80_PORT_INT_RECEIVED_BIT    ( 1 << 1 )


    typedef enum en_PIOZ80_PORT_INT {
        // klidovy stav
        PIOZ80_PORT_INT_NONE = 0x00,
        // port eviduje interrupt a ceka na vyrizeni
        PIOZ80_PORT_INT_PENDING = 0x01,
        // port eviduje interrupt, ktery je prave odbavovan
        PIOZ80_PORT_INT_RECEIVED = 0x02,
        // port eviduje interrupt, ktery je prave odbavovan a uz tam ceka dalsi udalost na vyrizeni
        PIOZ80_PORT_INT_REPENDING = 0x03,
    } en_PIOZ80_PORT_INT;


    typedef enum en_PIOZ80_ICFNC_RESULT {
        PIOZ80_INTFNC_RESULT_FALSE = 0,
        PIOZ80_INTFNC_RESULT_TRUE
    } en_PIOZ80_ICFNC_RESULT;


    typedef enum en_PIOZ80_PORT_EVENT {
        PIOZ80_PORT_EVENT_RESET = 0,
        // udalosti vytvorene zmenou napeti na skutecnych pinech
        // aktivace pripadneho interruptu je vystavena prakticky ihned
        PIOZ80_PORT_EVENT_PA4_CTC0, // udalost vznikla zmenou OUT0 obvodu 8253 (MZ-800 /CTC0, MZ-1500 INTT0, viz PIOZ80_PA4_FROM_CTC0_OUT)
        PIOZ80_PORT_EVENT_PA5_VBLN, // udalost vznikla zmenou vstupu PA5: MZ-800 /VBLN, MZ-1500 OUT2 citace 2 (PIOZ80_PA5_IS_CTC2_OUT)
        PIOZ80_PORT_EVENT_PA01_PRINTER, // periodicka resync stavu tiskarny/plotteru (PA0 BUSY, PA1 status)

        // interni udalosti vznikle na zaklade IORQ - pripadny int je vystaven ihned

        // aktivace pripadneho interruptu je vystavena ihned uvnitr IORQ
        PIOZ80_PORT_EVENT_INTERNAL_MODE3_LEAVED, // doslo ke zmene MODE3 na MOD0, 1, 2
        PIOZ80_PORT_EVENT_INTERNAL_WR_DATA, // doslo k zapisu do data output registru
        PIOZ80_PORT_EVENT_INTERNAL_CHANGED_IC_FNCLVL, // doslo ke zmene Interrupt Controll (ICW)
        PIOZ80_PORT_EVENT_INTERNAL_CHANGED_IOMSK, // zmena I/O mask v MODE3 (IOMCW)

        // deaktivace pripadneho interruptu nasleduje ihned uvnitr IORQ
        PIOZ80_PORT_EVENT_INTERNAL_INT_PENDING_RESET, // v ICW byl nastaven ICMSK_BIT - interrupt reset

        // interni udalosti vznikle na zaklade sledovani sbernice CPU Z80

        // casovani neemulujeme - deaktivace INT po 3 CPU taktech 
        PIOZ80_PORT_EVENT_CPUBUS_INTACK, // CPU potvrdil prijeti interruptu
        // deaktivace IEO ihned, pokud uz je nejaky port ve stavu PENDING, tak aktivace INT ihned uvnitr RETI instrukce
        // casovani neemulujeme - zmena nastane 4 CPU takty po zacatku RETI
        PIOZ80_PORT_EVENT_CPUBUS_RETI, // CPU oznamil navrat z obsluhy interruptu

        // deaktivace ihned
        // aktivace pripadneho interruptu probehne az 3 CPU takty po ukonceni IORQ
        PIOZ80_PORT_EVENT_INTERNAL_CHANGED_ICENA, // v ICW byl nastaven ICMSK_BIT - interrupt reset

    } en_PIOZ80_PORT_EVENT;


    typedef struct st_PIOZ80_PORT {
        en_PIOZ80_PORT_ID port_id;
        en_PIOZ80_PORT_MODE mode; // Mode Control Register
        uint8_t io_mask; // I/O Select Register (8 bitu, 0 - vystup, 1 - vstup)
        en_PIOZ80_EXPECT ctrl_expect;
        uint8_t data_output; // Data Output Registr
        uint8_t masked_input;
        uint8_t interrupt_vector; // 7 bitu - 1. bit je vzdy '0'
        en_PIOZ80_ICFNC icfnc;
        en_PIOZ80_ICLVL iclvl; // Mask Control Registr
        uint8_t icmask; // Interrupt Controll Mask - 8 bitu, 0 - on, 1 - off )
        en_PIOZ80_ICENA icena;
        en_PIOZ80_PORT_INT port_int;
        en_PIOZ80_ICFNC_RESULT last_intfnc_result;
    } st_PIOZ80_PORT;


    /**
     * Standard rozhraní tiskárny (zadní DIP přepínač SW2+SW3 na MZ-800).
     *
     * SW2 a SW3 (oba musí být ve stejné poloze) volí standard tiskárny.
     * V HW jsou výstupní řídicí signály brány A (PA6 = RESET/IRT, PA7 =
     * STROBE/RDP) vedeny přes hradlo XOR, jehož druhý vstup je řízen tímto
     * přepínačem - přepínač tedy mění POLARITU řídicích signálů na konektoru
     * tiskárny.
     *
     * - CENTRONICS (default, SW OFF): řídicí signály prochází bez inverze.
     * - MZ (SW ON): řídicí signály jsou invertované (XOR). MZ tiskárny/plotter
     *   (např. MZ-1P16) vyžadují tuto polaritu.
     *
     * Pozn.: směr inverze (která poloha invertuje) je modelován tak, aby
     * Centronics = pass-through; přesný směr se ověřuje empiricky proti
     * reálnému firmware plotteru.
     */
    typedef enum en_PIOZ80_PRINTER_STD {
        PIOZ80_PRINTER_STD_CENTRONICS = 0, /**< default; řídicí signály bez inverze */
        PIOZ80_PRINTER_STD_MZ,             /**< MZ printer/plotter; řídicí signály invertované */
    } en_PIOZ80_PRINTER_STD;

    typedef struct st_PIOZ80 {
        st_PIOZ80_PORT port [ PIOZ80_PORT_COUNT ];
        en_PIOZ80_INTERRUPT interrupt; // 0. bit INT, 1. bit IEO
        en_PIOZ80_PORT_ID interrupt_port_id; // brana, ktera o stavu interrupt rozhodla: zada (PENDING), nebo je v obsluze (RECEIVED)

        st_EMUEVENT icena_event;
        en_PIOZ80_PORT_ID icena_event_port_id;

        /* Standard tiskárny (zadní DIP SW2/SW3). Nastaven na default
         * (CENTRONICS) v pioz80_init memsetem; machine reset jím nehýbe
         * (fyzický přepínač). INI/CLI ho přepíše po initu. */
        en_PIOZ80_PRINTER_STD printer_std;
    } st_PIOZ80;

    extern st_PIOZ80 g_pioz80;

    /** TRUE, pokud je zvolen standard MZ printer (řídicí signály invertované). */
#define PIOZ80_TEST_PRINTER_MZ ( g_pioz80.printer_std == PIOZ80_PRINTER_STD_MZ )

    /* Debug/UI mirror: posledni byte zapsany na control port per port
     * (IORQ 0xFC pro Port A, 0xFD pro Port B). Z80 PIO control je
     * sequencer - HW samotne registr neumi precist, navic po Mode Set
     * pro Mode 3 nasleduje IO_MASK byte a po ICW muze nasledovat
     * Interrupt Mask byte. Cache reflektuje posledni write byte tak,
     * jak ho CPU zapsal, bez ohledu na interpretaci. Default 0x00
     * dokud HW init nebyl proveden. */
    extern uint8_t g_pioz80_port_a_last_ctrl_byte;
    extern uint8_t g_pioz80_port_b_last_ctrl_byte;

    /**
     * @brief Ladicí zrcadlo: stav automatu řídicího portu PŘED zpracováním posledního zapsaného bajtu.
     *
     * Hodnota en_PIOZ80_EXPECT, kterou měl `port->ctrl_expect` ve chvíli,
     * kdy přišel bajt uložený v `g_pioz80_port_a/b_last_ctrl_byte`. Teprve
     * s ní jde poslední bajt správně vyložit (pioz80_ctrl_decode()):
     * `port->ctrl_expect` se zápisem Mode Control Word pro Mode 3 nebo
     * Interrupt Control Word s následující maskou posune dál.
     *
     * Zapisuje se na stejném místě jako `last_ctrl_byte`, nuluje se
     * v pioz80_init() (PIOZ80_CWSTATE_EXPECT_COMMAND) a do snapshotu se
     * neukládá. Na chování čipu nemá vliv.
     */
    extern uint8_t g_pioz80_port_a_last_ctrl_expect;
    /** @brief Totéž co g_pioz80_port_a_last_ctrl_expect pro port B. */
    extern uint8_t g_pioz80_port_b_last_ctrl_expect;

    /** @brief Druh bajtu zapsaného na řídicí port Z80 PIO. */
    typedef enum en_PIOZ80_CTRL_KIND {
        PIOZ80_CTRL_KIND_IVW = 0,   /**< Interrupt Vector Word (bit 0 = 0). */
        PIOZ80_CTRL_KIND_MCW,       /**< Mode Control Word (D3-D0 = 1111). */
        PIOZ80_CTRL_KIND_ICW,       /**< Interrupt Control Word (D3-D0 = 0111). */
        PIOZ80_CTRL_KIND_IDW,       /**< Interrupt Disable Word (D3-D0 = 0011). */
        PIOZ80_CTRL_KIND_INVALID,   /**< Neplatné řídicí slovo (jiná kombinace D3-D0 s bitem 0 = 1). */
        PIOZ80_CTRL_KIND_IO_SELECT, /**< Bajt výběru směru po Mode Control Word pro Mode 3. */
        PIOZ80_CTRL_KIND_INT_MASK   /**< Bajt masky přerušení po Interrupt Control Word s bitem masky. */
    } en_PIOZ80_CTRL_KIND;

    /**
     * @brief Výklad jednoho bajtu zapsaného na řídicí port Z80 PIO.
     *
     * Platná jsou jen pole patřící k `kind`; ostatní jsou nulová.
     */
    typedef struct st_PIOZ80_CTRL_DECODE {
        en_PIOZ80_CTRL_KIND kind; /**< druh bajtu */
        uint8_t value;            /**< zapsaný bajt beze změny (IO_SELECT, INT_MASK) */
        uint8_t vector;           /**< IVW: vektor přerušení (bajt s nulovým bitem 0) */
        uint8_t mode;             /**< MCW: číslo módu 0 až 3 (en_PIOZ80_PORT_MODE) */
        uint8_t icena;            /**< ICW a IDW: 1 = přerušení povoleno (bit 7) */
        uint8_t icfnc;            /**< ICW: 1 = AND, 0 = OR (bit 6) */
        uint8_t iclvl;            /**< ICW: 1 = HIGH, 0 = LOW (bit 5) */
        uint8_t mask_follows;     /**< ICW: 1 = následuje bajt masky (bit 4) */
        uint8_t cmd;              /**< INVALID: dolní čtyři bity bajtu */
    } st_PIOZ80_CTRL_DECODE;

    /**
     * @brief Vyloží bajt zapsaný na řídicí port stejně, jako ho zpracuje pioz80_port_wr_ctrl().
     *
     * Čistá funkce: nečte ani nemění stav čipu.
     *
     * @param byte          Zapsaný bajt.
     * @param expect_before Stav automatu řídicího portu před zápisem bajtu
     *                      (`g_pioz80_port_a/b_last_ctrl_expect`); neznámá hodnota se bere jako
     *                      PIOZ80_CWSTATE_EXPECT_COMMAND.
     * @param[out] out      Výklad; nesmí být NULL.
     */
    extern void pioz80_ctrl_decode ( uint8_t byte, en_PIOZ80_EXPECT expect_before, st_PIOZ80_CTRL_DECODE *out );


    extern void pioz80_init ( void );
    extern void pioz80_reset ( void );

    /**
     * @brief Nastaví standard rozhraní tiskárny (zadní DIP SW2/SW3).
     * @param std PIOZ80_PRINTER_STD_CENTRONICS nebo PIOZ80_PRINTER_STD_MZ.
     */
    extern void pioz80_set_printer_std ( en_PIOZ80_PRINTER_STD std );

    /** @brief Vrátí aktuální standard rozhraní tiskárny. */
    extern en_PIOZ80_PRINTER_STD pioz80_get_printer_std ( void );

    extern uint8_t pioz80_read_byte ( en_PIOZ80_ADDR addr );
    extern void pioz80_write_byte ( en_PIOZ80_ADDR addr, uint8_t value );

    extern uint8_t pioz80_interrupt_ack_im2_cb ( z80_t *cpu, void *user_data );
    extern void pioz80_interrupt_ack ( void );

    extern void pioz80_interrupt_reti_cb ( z80_t *cpu, void *user_data );

    extern void pioz80_port_id_event ( en_PIOZ80_PORT_ID port_id, en_PIOZ80_PORT_EVENT port_event, int pinvalue );

    extern void pioz80_input_resync ( void );

    extern void pioz80_icena_event ( void );

    #define pioz80_get_icena_event_pointer() ( &g_pioz80.icena_event )

#include "gdg/video.h"
/**
 * @brief Konec snímku: posune čekající událost ICENA o délku skončeného snímku.
 *
 * Délka je gdg_get_ending_frame_ticks() (na MZ-800 ji zkracuje bit CKSW).
 * Makro se rozvíjí v mzarch.c, kde je hlavička GDG vložená.
 */
#define pioz80_on_screen_done_event() {\
    if ( (int)g_pioz80.icena_event.ticks != -1 ) {\
        g_pioz80.icena_event.ticks -= gdg_get_ending_frame_ticks();\
    };\
}


#ifdef __cplusplus
}
#endif

#endif /* PIOZ80_H */

