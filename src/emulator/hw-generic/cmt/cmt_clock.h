/**
 * @file   cmt_clock.h
 * @brief  Časová základna kazety: převod času pásky na takty GDG podle krystalu.
 *
 * Páska je zdroj s vlastním časem: WAV a CSW mají vzorkovací frekvenci, TZX
 * a profily TMZ T-stavy nebo jinou časovou základnu (TIMEBASE), UniCMT
 * a vlastní pulzy mikrosekundy, pauzy milisekundy. Takty GDG emulovaného
 * stroje trvají ve skutečném čase 1 / GDGCLK_REAL_BASE sekundy (krystal,
 * gdgclk.h), proto kazeta převádí sekundy na takty přes CMT_TICKS_PER_SEC.
 * Stream přehrávaného bloku má frekvenci CMT_STREAM_RATE, takže vzorek
 * streamu je jeden takt GDG.
 *
 * Důsledky:
 * - T-stavový profil s TIMEBASE 3 546 895 (= krystal MZ-800 / 5) dá na
 *   MZ-800 přesně 5 taktů na T-stav,
 * - profil MZ800EMU-CMT (každé MZF) má TIMEBASE 17 734 475, takže MZF hraje
 *   na MZ-800 a MZ-700 PAL tytéž takty jako před změnou (sada Intercopy
 *   LONG 8335 / 8760, SHORT 4356 / 4930); na MZ-1500 a MZ-700 NTSC se
 *   převzorkuje na jejich krystal,
 * - WAV 44 100 Hz dá `sekundy * GDGCLK_REAL_BASE` taktů.
 *
 * Jmenovitý takt GDGCLK_BASE zůstává (nejde o signál pásky, rozdíl 0,07 až
 * 0,13 % je pro ně nepodstatný a patří k determinismu jako dřív): mez
 * automatického zastavení nahrávání (rec_autostop_s), CPU Boost (5 s bez
 * zápisu) a mez délky záznamu (CMTTMZ_REC_MAX_SECONDS).
 *
 * Bez přepínače: makra jsou konstanty sestavení.
 */

#ifndef CMT_CLOCK_H
#define CMT_CLOCK_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#include "hw-generic/gdg/gdgclk.h"

    /**
     * @brief Takty GDG za sekundu času pásky (krystal), typ uint64_t.
     *
     * `takty = sekundy * CMT_TICKS_PER_SEC`, `sekundy = takty /
     * CMT_TICKS_PER_SEC`. PAL 17 734 475, NTSC 14 318 180. Typ uint64_t,
     * aby součin s počtem taktů nebo vzorků nepřetekl v typu int.
     */
#define CMT_TICKS_PER_SEC GDGCLK_REAL_TICKS_PER_SEC

    /**
     * @brief Vzorkovací frekvence streamu přehrávaného bloku v Hz (= CMT_TICKS_PER_SEC), typ uint32_t.
     *
     * Player TapeMZ generuje stream bloku s touto frekvencí; vzorek streamu
     * je jeden takt GDG. Hodnota se vejde do uint32_t (pole frekvence
     * vstreamu a konfigurace playeru).
     */
#define CMT_STREAM_RATE ((uint32_t) GDGCLK_REAL_BASE)

    /**
     * @brief Převede čas pásky v milisekundách na takty GDG (zaokrouhlí dolů).
     *
     * Pozice v bloku zadaná člověkem nebo přes MCP (ruční převíjení) je
     * v ms; jádro počítá v taktech (cmt_tape_set_position()).
     *
     * @param ms Čas v ms.
     * @return Takty GDG (ms * CMT_TICKS_PER_SEC / 1000); bez přetečení pro celý rozsah uint32_t.
     */
    static inline uint64_t cmt_ms_to_ticks ( uint32_t ms ) {
        return (uint64_t) ms * (uint64_t) CMT_TICKS_PER_SEC / 1000u;
    }

#ifdef __cplusplus
}
#endif

#endif /* CMT_CLOCK_H */
