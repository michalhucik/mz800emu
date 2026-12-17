/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file gide_card.h
 * @brief Karta GIDE: dekodér offsetu, fáze bajtů slova a dva záchytné registry.
 *
 * Střední vrstva nad @ref gide_ata.h (disky) a @ref gide_rtc.h (hodiny). Modul nezná
 * emulátor ani základní adresu karty: volající předá celou adresu portu a modul
 * použije jen offset `addr & 0Fh` a pro RTC adresu `(addr >> 8) & 0Fh`.
 * Veškerý stav je ve struktuře @ref st_GIDE_CARD (snapshot, hash).
 *
 * Tabulka offsetů (zdrojem jsou rovnice GAL):
 *  - 0 až 3: karta nereaguje (selq = sel * iorq * (a3 + a2) v gide2.pds; GIDE.txt, kap. 6:
 *    "addresses x0 to x3 are not used at all"); čtení i zápis se chová jako offset 4,
 *  - 4: nikdo nebudí, čtení vrací nebuzenou sběrnici, zápis bez účinku,
 *  - 5: RTC, registr podle adresových bitů A8 až A11, data v bitech 0 až 3,
 *  - 6: Alternate Status (čtení) / Device Control (zápis),
 *  - 7: Drive Address (čtení vrací FFh), zápis bez účinku,
 *  - 8: datový registr po bajtech (nízký bajt první), přepíná fázi,
 *  - 9 až 15: registry ATA 1 až 7, nulují fázi.
 * Přístupy na offsety 4 až 7 fázi nikdy nemění.
 */
#ifndef GIDE_CARD_H
#define GIDE_CARD_H

#include <stdint.h>
#include <stdbool.h>

#include "gide_ata.h"
#include "gide_rtc.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Stav karty.
 *
 * Invarianty: `phase` je 0 nebo 1. Fáze je společná pro čtení i zápis (jeden
 * klopný obvod LH). Vlastnictví: struktura vlastní oba podřízené modely, úložiště
 * disků a zdroj času patří volajícímu.
 */
typedef struct st_GIDE_CARD {
    st_GIDE_ATA ata;   /**< Dva disky ATA. */
    st_GIDE_RTC rtc;   /**< Hodiny RTC 72421. */
    uint8_t phase;     /**< LH: 0 = příští bajt je dolní, 1 = horní. */
    uint8_t latch_lo;  /**< IC3: zachycený dolní bajt slova pro zápis. */
    uint8_t latch_hi;  /**< IC4: zachycený horní bajt slova pro čtení. */
} st_GIDE_CARD;

/**
 * @brief Inicializuje kartu jako po zapnutí napájení, RTC se nastaví podle zdroje času.
 * @param c    Karta (přepíše se celá).
 * @param io   Zpětná volání úložiště disků (viz @ref gide_ata_init).
 * @param now  Zdroj času RTC (viz @ref gide_rtc_init), může být NULL.
 * @param user Argument zdroje času.
 */
void gide_card_init(st_GIDE_CARD *c, const st_GIDE_ATA_IO *io, gide_rtc_now_cb now, void *user);

/**
 * @brief Zapnutí napájení: fáze 0, oba záchyty FFh, reset disků bez posledních příkazů. RTC se nemění (baterie).
 *
 * Hodnoty fáze 0 a záchytů FFh jsou volba modelu [neověřeno]. Média zůstávají.
 * @param c Karta.
 */
void gide_card_power_on(st_GIDE_CARD *c);

/**
 * @brief RESET stroje: reset disků a nulování HOLD a RESET v RTC. Fáze a záchyty se nemění.
 * @param c Karta.
 */
void gide_card_reset(st_GIDE_CARD *c);

/**
 * @brief Čtení z portu karty včetně vedlejších účinků (posun fáze, čtení disku, posun času RTC).
 *
 * Vrácená hodnota a maska `driven` jsou stejné jako u @ref gide_card_peek; čas zdroje RTC
 * se při čtení offsetu 5 zjišťuje právě jednou.
 * @param c      Karta.
 * @param addr   Adresa portu (použije se `addr & 0Fh` a `(addr >> 8) & 0Fh`).
 * @param idle   Hodnota nebuzených bitů sběrnice (duch sběrnice nebo hodnota z `bus_idle`).
 * @param driven Výstup: maska bitů buzených kartou (00h = nikdo nebudí, 0Fh = RTC,
 *               FFh = karta). NULL se povoluje.
 * @return Hodnota na sběrnici: buzené bity z karty, ostatní z `idle`. U offsetů 6 až 15
 *         se buzení FFh bere i bez disků (budič karty drží sběrnici) [neověřeno].
 */
uint8_t gide_card_read(st_GIDE_CARD *c, uint16_t addr, uint8_t idle, uint8_t *driven);

/**
 * @brief Zápis na port karty.
 * @param c    Karta.
 * @param addr Adresa portu.
 * @param v    Zapisovaný bajt.
 * @return false = offset 0 až 4 (karta nereaguje, nic se nezměnilo), jinak true
 *         (i když zápis nemá účinek, například offset 7).
 */
bool gide_card_write(st_GIDE_CARD *c, uint16_t addr, uint8_t v);

/**
 * @brief Totéž co @ref gide_card_read bez jakékoli změny stavu (pro debugger).
 *
 * U offsetu 8 vrací bajt, který by vrátilo čtení: ve fázi 0 dolní bajt příštího slova
 * disku, ve fázi 1 `latch_hi`. Celý stav karty zůstává beze změny.
 * @param c      Karta (nemění se).
 * @param addr   Adresa portu.
 * @param idle   Hodnota nebuzených bitů.
 * @param driven Výstup: maska buzených bitů; NULL se povoluje.
 * @return Hodnota na sběrnici.
 */
uint8_t gide_card_peek(const st_GIDE_CARD *c, uint16_t addr, uint8_t idle, uint8_t *driven);

/**
 * @brief Je stav karty takový, do jakého se model může dostat? (kontrola snapshotu)
 * @param c Karta; zpětná volání se nekontrolují.
 * @return true = platná fáze, disky (@ref gide_ata_state_valid) i hodiny (@ref gide_rtc_state_valid).
 */
bool gide_card_state_valid(const st_GIDE_CARD *c);

#ifdef __cplusplus
}
#endif

#endif /* GIDE_CARD_H */
