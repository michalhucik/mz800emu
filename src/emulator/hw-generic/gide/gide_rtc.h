/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file gide_rtc.h
 * @brief Model hodin reálného času RTC 72421 (Epson) na kartě GIDE.
 *
 * Modul nezná emulátor, nemá globální proměnné. Zdroj času obstarává zpětné volání
 * @ref gide_rtc_now_cb (občanský čas jako sekundy od 1970-01-01 bez časového pásma).
 * Veškerý stav je ve struktuře @ref st_GIDE_RTC, aby šel uložit do snapshotu a
 * zahrnout do hashe; mimo ni se nic neukládá.
 *
 * Model čte čas zdroje jen při přístupu: dvojice `digit` + `last_now` říká, že
 * číslice platí pro čas zdroje `last_now`. Při přístupu se číslice posunou o rozdíl
 * `now() - last_now`. Rozlišení je celá sekunda.
 *
 * Doklady jsou z manuálu RTC-72421 / 72423 (Epson, MQ-162-02, dále jen "manuál"):
 * tabulka registrů na str. 7 (oddíl Registers, 1. Register table), popis bitů tamtéž
 * (3. Functions of register bits), kapitoly o bitech HOLD, BUSY a 30s ADJ (oddíl
 * Control registers, (1), (2), (4)) a o registru H10 (oddíl Counter registers, (3)).
 * Volby bez dokladu jsou označeny `[neověřeno]` v komentářích u příslušného kódu
 * (normalizace neplatných hodnot, dělení století, výklad 12/24 h a bitu PM/AM, TEST,
 * den v týdnu 7, uvolnění HOLD při STOP nebo RESET).
 *
 * Bity řídicích registrů (manuál, str. 7, tabulka registrů):
 *  - D: bit 3 = 30s ADJ, bit 2 = IRQ FLAG, bit 1 = BUSY, bit 0 = HOLD,
 *  - E: bit 3 = t1, bit 2 = t0, bit 1 = ITRPT/STND, bit 0 = MASK,
 *  - F: bit 3 = TEST, bit 2 = 24/12 (1 = 24 h), bit 1 = STOP, bit 0 = RESET.
 */
#ifndef GIDE_RTC_H
#define GIDE_RTC_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Počet registrů s číslicemi (adresy 0 až 0Ch). */
#define GIDE_RTC_DIGITS 13

/** @brief Registr D, bit 3: 30s ADJ (zápis 1 provede korekci, čte se 0). */
#define GIDE_RTC_D_ADJ 0x08u
/** @brief Registr D, bit 2: IRQ FLAG (model přerušení nemá, čte se 0). */
#define GIDE_RTC_D_IRQ 0x04u
/** @brief Registr D, bit 1: BUSY (jen pro čtení, model: negace HOLD). */
#define GIDE_RTC_D_BUSY 0x02u
/** @brief Registr D, bit 0: HOLD (zmrazí číslice). */
#define GIDE_RTC_D_HOLD 0x01u

/** @brief Registr E, bit 1: ITRPT/STND (druh výstupu čipu, model jen ukládá). */
#define GIDE_RTC_E_ITRPT 0x02u
/** @brief Registr E, bit 0: MASK (výstup čipu vypnutý, model jen ukládá). */
#define GIDE_RTC_E_MASK 0x01u

/** @brief Registr F, bit 3: TEST (výrobní test, model jen ukládá). */
#define GIDE_RTC_F_TEST 0x08u
/** @brief Registr F, bit 2: 24/12 (1 = 24 hodin, 0 = 12 hodin s PM/AM). */
#define GIDE_RTC_F_24H 0x04u
/** @brief Registr F, bit 1: STOP (zastaví chod hodin). */
#define GIDE_RTC_F_STOP 0x02u
/** @brief Registr F, bit 0: RESET (nuluje část pod sekundou, zmrazí hodiny). */
#define GIDE_RTC_F_RESET 0x01u

/**
 * @brief Zpětné volání zdroje času.
 * @param user Ukazatel `user` předaný do @ref gide_rtc_init.
 * @return Občanský čas jako sekundy od 1970-01-01 00:00:00, bez časového pásma
 *         a letního času. Volání musí být bez vedlejších účinků na model.
 */
typedef int64_t (*gide_rtc_now_cb)(void *user);

/**
 * @brief Stav hodin RTC 72421.
 *
 * Invarianty: každé `digit[i]` má nastavené jen bity, které registr `i` fyzicky má
 * (masky: 0 a 2 a 4 a 6 a 8 a A a B = 0Fh, 1 a 3 = 07h, 5 = 07h, 7 = 03h,
 * 9 = 01h, C = 07h); `cd` je 0 nebo 1 (jen HOLD); `ce` a `cf` mají jen bity 0 až 3.
 * Registr 5 uchovává bity PM/AM (bit 2), h20 (bit 1), h10 (bit 0) tak, jak byly
 * zapsány; přepnutí 12/24 h mění jejich výklad, ne obsah. Číslice smějí obsahovat
 * neplatné hodnoty (např. 0Ah v jednotkách), model je při dalším posunu času
 * normalizuje aritmeticky.
 * Vlastnictví: struktura nic nevlastní; `user` patří volajícímu.
 */
typedef struct st_GIDE_RTC {
    uint8_t digit[GIDE_RTC_DIGITS]; /**< Registry 0 až 12, jak je program čte. */
    uint8_t cd;                     /**< Uložené bity registru D (jen HOLD, bit 0). */
    uint8_t ce;                     /**< Uložené bity registru E (t1, t0, ITRPT/STND, MASK). */
    uint8_t cf;                     /**< Uložené bity registru F (TEST, 24/12, STOP, RESET). */
    int64_t last_now;               /**< Čas zdroje, ke kterému `digit` platí. */
    gide_rtc_now_cb now;            /**< Zdroj času; NULL = čas se nikdy neposune. */
    void *user;                     /**< Argument zdroje času. */
} st_GIDE_RTC;

/**
 * @brief Inicializuje hodiny podle zdroje času.
 *
 * Číslice se nastaví na aktuální čas zdroje, den v týdnu 0 = neděle, `cd` = `ce` = 0,
 * `cf` = pouze bit 24/12 (24hodinový režim, STOP a RESET vypnuté).
 * @param r    Hodiny (přepíší se celé).
 * @param now  Zdroj času (kopíruje se ukazatel); NULL = čas 1970-01-01 a nikdy se neposune.
 * @param user Argument zdroje času.
 */
void gide_rtc_init(st_GIDE_RTC *r, gide_rtc_now_cb now, void *user);

/**
 * @brief Pin CS1: nuluje bity HOLD a RESET.
 *
 * Odpovídá manuálu (HOLD i RESET se nulují stažením CS1 dolů). Uvolnění HOLD se řídí
 * stejnými pravidly jako zápis 0 do HOLD, uvolnění RESET nic nedohání. STOP, 24/12,
 * TEST a registr E se nemění.
 * @param r Hodiny.
 */
void gide_rtc_reset(st_GIDE_RTC *r);

/**
 * @brief Čte registr; může posunout číslice podle času zdroje.
 * @param r   Hodiny.
 * @param reg Adresa 0 až 0Fh (vyšší bity se ignorují).
 * @return Hodnota v bitech 0 až 3 (ostatní bity jsou 0). Registr D vrací HOLD a BUSY,
 *         bity ADJ a IRQ FLAG jsou 0.
 */
uint8_t gide_rtc_read(st_GIDE_RTC *r, unsigned reg);

/**
 * @brief Zapisuje registr; bity bez významu se zahodí.
 *
 * Zápis do číslic se čte zpět beze změny až do dalšího přičtení času. Zápis 1 do bitu
 * ADJ registru D hned provede korekci 30 s a bit se nikam neuloží.
 * @param r   Hodiny.
 * @param reg Adresa 0 až 0Fh (vyšší bity se ignorují).
 * @param v   Zapisovaná hodnota, použije se jen dolní půlbajt.
 */
void gide_rtc_write(st_GIDE_RTC *r, unsigned reg, uint8_t v);

/**
 * @brief Totéž co @ref gide_rtc_read, ale beze změny stavu (pro debugger).
 * @param r   Hodiny (nemění se).
 * @param reg Adresa 0 až 0Fh.
 * @return Hodnota, kterou by vrátilo čtení v tomto okamžiku.
 */
uint8_t gide_rtc_peek(const st_GIDE_RTC *r, unsigned reg);

/**
 * @brief Splňuje stav hodin invarianty struktury? (kontrola snapshotu)
 * @param r Hodiny.
 * @return true = číslice i řídicí registry mají jen bity, které čip má; neplatné datum nevadí.
 */
bool gide_rtc_state_valid(const st_GIDE_RTC *r);

#ifdef __cplusplus
}
#endif

#endif /* GIDE_RTC_H */
