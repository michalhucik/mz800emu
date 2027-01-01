/**
 * @file cursor556.h
 * @brief Model oscilátoru blikání kurzoru (obvod 556 v astabilním zapojení).
 *
 * Výstup oscilátoru čte procesor jako PC6 obvodu 8255, nulovací vstup řídí
 * PA7 (aktivní v nule). Oscilátor je na všech strojích stejný a nezávisí na
 * obrazu (mz800-knowledge, hw/00-clock-domain.md).
 *
 * Model je běžný astabil 555: kondenzátor C49 se nabíjí přes R41 + R42
 * (výstup v jedničce) do 2/3 Vcc a vybíjí přes R42 (výstup v nule) do
 * 1/3 Vcc. Součástky R41 = 1,5 kOhm, R42 = 47 kOhm, C49 = 10 uF jsou ze
 * servisního manuálu str. 44. Nulování shodí klopný obvod: výstup jde do
 * nuly a kondenzátor se vybíjí, dokud nulování trvá, i pod 1/3 Vcc. Po
 * uvolnění výstup naběhne, jakmile je napětí pod 1/3 Vcc.
 *
 * Změřeno na jednom MZ-800 programem cur556.mzf (2027-01-01): nulování
 * v osmině až sedmi osminách doby v jedničce dává dobu v nule, která se
 * od modelu liší nejvýš o 0,4 % běžné doby v nule; první jednička po držení
 * nulování 100 ms až 1 s je do 0,6 % od modelu, po 3 s je o 1,2 % delší
 * (1,60 místo nejvýš 1,585 běžné doby).
 * Nulování opakované každých 92 T (26 us) drží výstup v nule trvale; to
 * model dává díky zpoždění náběhu CURSOR556_RISE_DELAY_US. BASIC 1Z-016
 * nuluje při PC6 = 0 každých 0,84 ms a kurzor bliká normálně.
 *
 * Čas je v taktech GDG od startu emulace (gdg_get_total_ticks()). Model se
 * nevyhodnocuje po instrukcích: stav se mění jen při změně PA7, výstup se
 * počítá při čtení z času příštího překlopení.
 */

#ifndef CURSOR556_H
#define CURSOR556_H

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Půlperioda signálu blikání kurzoru v mikrosekundách (průměr).
     *
     * Změřeno na šesti MZ-800: 330 až 368 ms, průměr asi 358 ms
     * (mz800-knowledge, hw/00-clock-domain.md).
     */
#define CURSOR556_HALF_PERIOD_US 358000

    /**
     * @brief Doba výstupu v nule (vybíjení přes R42) v mikrosekundách.
     *
     * Perioda 2 * CURSOR556_HALF_PERIOD_US rozdělená v poměru odporů
     * R42 : (R41 + R42) = 47 : 48,5.
     */
#define CURSOR556_LOW_US 352377

    /** @brief Doba výstupu v jedničce (nabíjení přes R41 + R42) v mikrosekundách. */
#define CURSOR556_HIGH_US 363623

    /**
     * @brief Zpoždění náběhu výstupu po uvolnění nulování v mikrosekundách.
     *
     * Měření na MZ-800 (program cur556.mzf, 2027-01-01): čtení PC6 10 T
     * (2,8 us) po uvolnění PA7 vrací nulu i tehdy, když je napětí pod
     * 1/3 Vcc, čtení asi 84 T (24 us) po uvolnění už jedničku. Zpoždění tedy
     * leží mezi 2,8 a 24 us; hodnota uvnitř toho rozmezí je zvolená
     * (hypotéza). Kde zpoždění vzniká (556, 8255, vedení), nevíme.
     */
#define CURSOR556_RISE_DELAY_US 10

    /**
     * @brief Stav oscilátoru.
     *
     * Invarianty:
     *  - out je 0 nebo 1, reset je 0 nebo 1,
     *  - při reset = 1 je out = 0,
     *  - release_ticks je čas posledního uvolnění nulování (0 = žádné nebylo),
     *  - flip_ticks je při out = 1 čas, kdy napětí dosáhne 2/3 Vcc (výstup
     *    spadne), při out = 0 čas, kdy napětí dosáhne 1/3 Vcc (výstup naběhne,
     *    pokud netrvá nulování). Při drženém nulování může ležet v minulosti.
     *
     * Stav platí k času poslední změny; výstup k jinému času dává
     * cursor556_peek(). Ukládá se do snapshotu.
     */
    typedef struct st_CURSOR556
    {
        uint8_t out;         /**< Výstup (PC6) k času poslední změny stavu. */
        uint8_t reset;       /**< 1 = nulování je aktivní (PA7 = 0). */
        uint64_t flip_ticks; /**< Čas příštího překlopení, viz invarianty. */
        uint64_t release_ticks; /**< Čas posledního uvolnění nulování (0 = žádné); náběh nenastane dřív než CURSOR556_RISE_DELAY_US po něm. */
    } st_CURSOR556;

    /**
     * @brief Uvede oscilátor do stavu po zapnutí a po resetu stroje.
     *
     * Výstup začíná nulou a naběhne po CURSOR556_LOW_US, stejně jako dřívější
     * čítač snímků začínal nulou. Jak začíná oscilátor na stroji, měřené není
     * [neověřeno].
     *
     * @param s Stav oscilátoru, nesmí být NULL.
     * @param now_ticks Současný čas v taktech GDG.
     * @param ticks_per_sec Počet taktů GDG za sekundu, větší než 0.
     * @post s->out == 0, s->reset == 0.
     */
    extern void cursor556_init(st_CURSOR556 *s, uint64_t now_ticks, uint32_t ticks_per_sec);

    /**
     * @brief Nastaví stav z dřívějšího čítače snímků (starý snapshot).
     *
     * Výstup se převezme, fáze uvnitř půlperiody se nezachovává: další
     * překlopení vyjde z času nula, tedy podle současného času.
     *
     * @param s Stav oscilátoru, nesmí být NULL.
     * @param out Výstup podle starého čítače (0 nebo 1).
     * @post s->reset == 0.
     */
    extern void cursor556_set_legacy(st_CURSOR556 *s, unsigned out);

    /**
     * @brief Vrátí výstup oscilátoru (PC6) v daném čase.
     *
     * Stav nemění, smí se volat z jiného vlákna než emulačního (čtení pro
     * debugger); takové čtení není synchronizované a může vrátit hodnotu
     * z okolí změny stavu.
     *
     * @param s Stav oscilátoru, nesmí být NULL.
     * @param now_ticks Čas v taktech GDG, neměl by být menší než čas poslední
     *        změny stavu.
     * @param ticks_per_sec Počet taktů GDG za sekundu, větší než 0.
     * @return 0 nebo 1.
     */
    extern unsigned cursor556_peek(const st_CURSOR556 *s, uint64_t now_ticks, uint32_t ticks_per_sec);

    /**
     * @brief Nastaví úroveň nulovacího vstupu (PA7) v daném čase.
     *
     * Sestupná hrana (active z 0 na 1) při výstupu v jedničce shodí výstup
     * a čas do náběhu určí podle toho, jak dlouho se kondenzátor nabíjel.
     * Při výstupu v nule jen zablokuje náběh po dobu nulování, čas dosažení
     * 1/3 Vcc nemění. Vzestupná hrana jen zapíše čas uvolnění: výstup naběhne
     * CURSOR556_RISE_DELAY_US po ní, pokud je napětí už pod 1/3 Vcc, jinak až
     * ho dosáhne; první doba v jedničce je pak delší o dobíjení z nižšího napětí.
     * Volání se stejnou úrovní stav nemění.
     *
     * @param s Stav oscilátoru, nesmí být NULL.
     * @param now_ticks Současný čas v taktech GDG.
     * @param ticks_per_sec Počet taktů GDG za sekundu, větší než 0.
     * @param active Nenulová hodnota = nulování aktivní (PA7 = 0).
     * @pre Volá jen emulační vlákno.
     */
    extern void cursor556_set_reset(st_CURSOR556 *s, uint64_t now_ticks, uint32_t ticks_per_sec, unsigned active);

#ifdef __cplusplus
}
#endif

#endif /* CURSOR556_H */
