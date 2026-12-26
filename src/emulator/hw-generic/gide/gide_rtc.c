/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file gide_rtc.c
 * @brief Model hodin RTC 72421 karty GIDE (viz gide_rtc.h).
 *
 * Datum se počítá vlastní celočíselnou aritmetikou (dny od 1970-01-01, proleptický
 * gregoriánský kalendář), nezávisle na časovém pásmu, letním čase a `mktime()`.
 * Posun času se počítá jedním výpočtem, ne smyčkou po sekundách, takže skoky o roky
 * nic nestojí.
 */

#include "gide_rtc.h"

#include <stddef.h>

/** @brief Počet sekund ve dni. */
#define SECS_PER_DAY 86400

/** @brief Největší povolený posun času jednoho kroku (sekundy); větší se ořízne. */
#define MAX_DELTA ((int64_t)1 << 55)

/**
 * @brief Masky fyzicky existujících bitů číslicových registrů 0 až 12
 *        (manuál, str. 7, tabulka registrů; "*" = nepoužitý bit).
 */
static const uint8_t k_digit_mask[GIDE_RTC_DIGITS] = {
    0x0F, 0x07, 0x0F, 0x07, 0x0F, 0x07, 0x0F, 0x03, 0x0F, 0x01, 0x0F, 0x0F, 0x07};

/**
 * @brief Dělení se zaokrouhlením dolů.
 * @param a Dělenec.
 * @param b Dělitel, kladný.
 * @return Podíl zaokrouhlený k zápornému nekonečnu.
 */
static int64_t floor_div(int64_t a, int64_t b)
{
    int64_t q = a / b;
    return ((a % b) < 0) ? q - 1 : q;
}

/**
 * @brief Zbytek po dělení, vždy v rozsahu 0 až b-1.
 * @param a Dělenec.
 * @param b Dělitel, kladný.
 * @return Nezáporný zbytek.
 */
static int64_t floor_mod(int64_t a, int64_t b)
{
    int64_t m = a % b;
    return (m < 0) ? m + b : m;
}

/**
 * @brief Převede občanské datum na počet dní od 1970-01-01.
 * @param y Rok (libovolné celé číslo).
 * @param m Měsíc 1 až 12.
 * @param d Den v měsíci (smí překročit délku měsíce, pak se datum posune dál).
 * @return Počet dní od 1970-01-01.
 */
static int64_t days_from_civil(int64_t y, unsigned m, int64_t d)
{
    y -= (m <= 2);
    int64_t era = floor_div(y, 400);
    int64_t yoe = y - era * 400;
    int64_t mp = (m > 2) ? (int64_t)m - 3 : (int64_t)m + 9;
    int64_t doy = (153 * mp + 2) / 5;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468 + (d - 1);
}

/**
 * @brief Převede počet dní od 1970-01-01 na občanské datum.
 * @param z   Počet dní od 1970-01-01.
 * @param y   Výstup: rok.
 * @param m   Výstup: měsíc 1 až 12.
 * @param d   Výstup: den 1 až 31.
 */
static void civil_from_days(int64_t z, int64_t *y, unsigned *m, unsigned *d)
{
    z += 719468;
    int64_t era = floor_div(z, 146097);
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t yy = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    *d = (unsigned)(doy - (153 * mp + 2) / 5 + 1);
    *m = (unsigned)(mp < 10 ? mp + 3 : mp - 9);
    *y = yy + (*m <= 2);
}

/**
 * @brief Vrátí aktuální čas zdroje.
 * @param r Hodiny.
 * @return Čas zdroje; bez zdroje `last_now` (čas se neposouvá).
 */
static int64_t fetch_now(const st_GIDE_RTC *r)
{
    return r->now ? r->now(r->user) : r->last_now;
}

/**
 * @brief Je chod číslic zmrazený (HOLD, STOP nebo RESET)?
 * @param r Hodiny.
 * @return Nenulové, pokud je zmrazený.
 */
static int is_frozen(const st_GIDE_RTC *r)
{
    return (r->cd & GIDE_RTC_D_HOLD) || (r->cf & (GIDE_RTC_F_STOP | GIDE_RTC_F_RESET));
}

/**
 * @brief Přečte hodiny v číslicích registrů jako počet sekund od 1970.
 *
 * Neplatné číslice (např. 0Ah v jednotkách, 31. únor) se převedou aritmeticky.
 * Rok 80 až 99 = 19xx, 00 až 79 = 20xx (rok se nejdřív zredukuje modulo 100).
 * V režimu 12 h se hodina bere jako (h modulo 12) + 12 při PM (bit 2 registru 5).
 * `[neověřeno]` (manuál tyto případy nepopisuje, jde o volby modelu): aritmetická normalizace
 * neplatného data a číslic; rozdělení století 80 až 99 = 19xx, 00 až 79 = 20xx; v režimu 12 h
 * se hodina redukuje modulo 12 i při nastaveném bitu h20 (manuál jen říká, že h20 má být 0).
 * @param r Hodiny.
 * @return Sekundy od 1970-01-01 00:00:00.
 */
static int64_t digits_to_total(const st_GIDE_RTC *r)
{
    int64_t sec = (r->digit[1] & 7) * 10 + (r->digit[0] & 15);
    int64_t min = (r->digit[3] & 7) * 10 + (r->digit[2] & 15);
    int64_t hour = (r->digit[5] & 3) * 10 + (r->digit[4] & 15);
    int64_t day = (r->digit[7] & 3) * 10 + (r->digit[6] & 15);
    int64_t mon = (r->digit[9] & 1) * 10 + (r->digit[8] & 15);
    int64_t yy = ((r->digit[0xB] & 15) * 10 + (r->digit[0xA] & 15)) % 100;
    int64_t year = (yy >= 80) ? 1900 + yy : 2000 + yy;

    if (!(r->cf & GIDE_RTC_F_24H))
        hour = (hour % 12) + (((r->digit[5] >> 2) & 1) ? 12 : 0);

    /* Měsíc mimo 1 až 12 se převede aritmeticky (0 = prosinec předchozího roku). */
    int64_t m0 = mon - 1;
    year += floor_div(m0, 12);
    m0 = floor_mod(m0, 12);
    int64_t days = days_from_civil(year, (unsigned)(m0 + 1), day);
    return days * SECS_PER_DAY + hour * 3600 + min * 60 + sec;
}

/**
 * @brief Uloží počet sekund od 1970 do číslic registrů 0 až 11 (platné datum a čas).
 *
 * Rok se ukládá modulo 100. V režimu 12 h se zapíše PM/AM a hodina 1 až 12
 * (0 h = 12 AM), v režimu 24 h je bit PM/AM nulový. Registr 12 (den v týdnu) se nemění.
 * @param r     Hodiny.
 * @param total Sekundy od 1970-01-01 00:00:00.
 */
static void total_to_digits(st_GIDE_RTC *r, int64_t total)
{
    int64_t days = floor_div(total, SECS_PER_DAY);
    int64_t rem = total - days * SECS_PER_DAY;
    int64_t y;
    unsigned m, d;
    civil_from_days(days, &y, &m, &d);

    unsigned hour = (unsigned)(rem / 3600);
    unsigned min = (unsigned)((rem % 3600) / 60);
    unsigned sec = (unsigned)(rem % 60);
    unsigned yy = (unsigned)floor_mod(y, 100);
    unsigned h10;

    if (r->cf & GIDE_RTC_F_24H) {
        h10 = hour / 10;
        r->digit[4] = (uint8_t)(hour % 10);
    } else {
        unsigned h12 = hour % 12;
        if (h12 == 0)
            h12 = 12;
        h10 = (hour >= 12 ? 4u : 0u) | (h12 / 10);
        r->digit[4] = (uint8_t)(h12 % 10);
    }
    r->digit[0] = (uint8_t)(sec % 10);
    r->digit[1] = (uint8_t)(sec / 10);
    r->digit[2] = (uint8_t)(min % 10);
    r->digit[3] = (uint8_t)(min / 10);
    r->digit[5] = (uint8_t)h10;
    r->digit[6] = (uint8_t)(d % 10);
    r->digit[7] = (uint8_t)(d / 10);
    r->digit[8] = (uint8_t)(m % 10);
    r->digit[9] = (uint8_t)(m / 10);
    r->digit[0xA] = (uint8_t)(yy % 10);
    r->digit[0xB] = (uint8_t)(yy / 10);
}

/**
 * @brief Posune číslice (včetně dne v týdnu) o počet sekund, i záporný.
 *
 * Neplatné datum a čas se přitom normalizují aritmeticky. Den v týdnu se posune
 * o počet přejitých půlnocí modulo 7 a vždy se zredukuje do rozsahu 0 až 6.
 * `[neověřeno]`: hodnota 7 v registru dne v týdnu (fyzicky zapsatelná) se zredukuje až
 * při dalším posunu času, do té doby se čte tak, jak byla zapsána.
 * Delta se ořízne na ±2^55 s.
 * @param r     Hodiny.
 * @param delta Posun v sekundách.
 */
static void apply_delta(st_GIDE_RTC *r, int64_t delta)
{
    if (delta > MAX_DELTA)
        delta = MAX_DELTA;
    if (delta < -MAX_DELTA)
        delta = -MAX_DELTA;
    int64_t old_total = digits_to_total(r);
    int64_t new_total = old_total + delta;
    int64_t dd = floor_div(new_total, SECS_PER_DAY) - floor_div(old_total, SECS_PER_DAY);
    total_to_digits(r, new_total);
    r->digit[0xC] = (uint8_t)floor_mod((int64_t)(r->digit[0xC] & 7) + floor_mod(dd, 7), 7);
}

/**
 * @brief Posune číslice podle času zdroje, pokud nejsou zmrazené.
 *
 * Při zmrazení (HOLD, STOP, RESET) se nic nemění a `last_now` zůstane na okamžiku
 * zmrazení. Rozdíl 0 číslice nemění.
 * @param r Hodiny.
 */
static void rtc_sync(st_GIDE_RTC *r)
{
    if (is_frozen(r))
        return;
    int64_t now = fetch_now(r);
    int64_t a = now > MAX_DELTA ? MAX_DELTA : (now < -MAX_DELTA ? -MAX_DELTA : now);
    int64_t b = r->last_now > MAX_DELTA ? MAX_DELTA : (r->last_now < -MAX_DELTA ? -MAX_DELTA : r->last_now);
    if (a != b)
        apply_delta(r, a - b);
    r->last_now = now;
}

/**
 * @brief Nastaví řídicí bity D a F a provede přechody (uvolnění HOLD, STOP, RESET).
 *
 * Předpoklad: volající už provedl @ref rtc_sync podle starého stavu.
 * HOLD 1 -> 0 přičte 1 s, pokud od zmrazení uplynula aspoň jedna sekunda zdroje
 * a není nastaven STOP ani RESET (ani před, ani po změně; manuál: zadržená
 * inkrementace se doplní jednou). Uvolnění STOP nebo RESET nic nedohání.
 * `[neověřeno]`: uvolnění HOLD při nastaveném STOP nebo RESET nic nedožene (manuál tuto
 * kombinaci nepopisuje).
 * Při uvolnění HOLD i STOP nebo RESET se `last_now` nastaví na aktuální čas zdroje; záporný rozdíl se bere
 * jako 0.
 * @param r      Hodiny.
 * @param new_cd Nový registr D (jen bit HOLD).
 * @param new_cf Nový registr F.
 */
static void apply_ctl(st_GIDE_RTC *r, uint8_t new_cd, uint8_t new_cf)
{
    const uint8_t sr = GIDE_RTC_F_STOP | GIDE_RTC_F_RESET;
    int hold_old = r->cd & GIDE_RTC_D_HOLD;
    int sr_old = r->cf & sr;
    new_cd &= GIDE_RTC_D_HOLD;
    new_cf &= 0x0F;
    int hold_new = new_cd & GIDE_RTC_D_HOLD;
    int sr_new = new_cf & sr;
    r->cd = new_cd;
    r->cf = new_cf;

    int64_t now = fetch_now(r);
    if (hold_old && !hold_new) {
        if (!sr_old && !sr_new && now > r->last_now)
            apply_delta(r, 1);
        r->last_now = now;
    }
    if (sr_old && !sr_new)
        r->last_now = now;
}

void gide_rtc_init(st_GIDE_RTC *r, gide_rtc_now_cb now, void *user)
{
    for (size_t i = 0; i < sizeof(*r); i++)
        ((uint8_t *)r)[i] = 0;
    r->now = now;
    r->user = user;
    r->cf = GIDE_RTC_F_24H;
    int64_t t = fetch_now(r);
    r->last_now = t;
    total_to_digits(r, t > MAX_DELTA ? MAX_DELTA : (t < -MAX_DELTA ? -MAX_DELTA : t));
    /* 1970-01-01 byl čtvrtek; 0 = neděle. */
    r->digit[0xC] = (uint8_t)floor_mod(floor_div(t, SECS_PER_DAY) + 4, 7);
}

void gide_rtc_reset(st_GIDE_RTC *r)
{
    rtc_sync(r);
    apply_ctl(r, (uint8_t)(r->cd & ~GIDE_RTC_D_HOLD), (uint8_t)(r->cf & ~GIDE_RTC_F_RESET));
}

/**
 * @brief Hodnota registru podle aktuálního stavu, bez posunu času.
 * @param r   Hodiny.
 * @param reg Adresa 0 až 0Fh.
 * @return Bity 0 až 3 registru.
 */
static uint8_t reg_value(const st_GIDE_RTC *r, unsigned reg)
{
    if (reg < GIDE_RTC_DIGITS) {
        uint8_t v = (uint8_t)(r->digit[reg] & k_digit_mask[reg]);
        /* V režimu 24 h je bit PM/AM registru 5 vždy 0 (manuál, str. 7). `[neověřeno]`: obsah bitu
         * se uchová a po přepnutí na 12 h se znovu objeví (model přepnutí mění výklad, ne obsah). */
        if (reg == 5 && (r->cf & GIDE_RTC_F_24H))
            v &= 3;
        return v;
    }
    if (reg == 0xD)
        return (r->cd & GIDE_RTC_D_HOLD) ? GIDE_RTC_D_HOLD : GIDE_RTC_D_BUSY;
    if (reg == 0xE)
        return (uint8_t)(r->ce & 0x0F);
    return (uint8_t)(r->cf & 0x0F);
}

uint8_t gide_rtc_read(st_GIDE_RTC *r, unsigned reg)
{
    reg &= 0x0F;
    rtc_sync(r);
    return reg_value(r, reg);
}

void gide_rtc_write(st_GIDE_RTC *r, unsigned reg, uint8_t v)
{
    reg &= 0x0F;
    v &= 0x0F;
    rtc_sync(r);
    if (reg < GIDE_RTC_DIGITS) {
        r->digit[reg] = (uint8_t)(v & k_digit_mask[reg]);
    } else if (reg == 0xD) {
        apply_ctl(r, v, r->cf);
        if (v & GIDE_RTC_D_ADJ) {
            /* Korekce 30 s: 0 až 29 -> 00, 30 až 59 -> 00 a minuta + 1 (manuál, oddíl 30-second ADJ bit). */
            /* Zaokrouhlení celkového času na minutu; sekundy 60 a více (neplatné číslice) se
             * při tom normalizují, i když je posun 0. */
            int64_t sec = (r->digit[1] & 7) * 10 + (r->digit[0] & 15);
            int64_t rem = floor_mod(digits_to_total(r), 60);
            int64_t delta = (rem >= 30) ? 60 - rem : -rem;
            if (delta != 0 || sec >= 60)
                apply_delta(r, delta);
        }
    } else if (reg == 0xE) {
        /* Bity t1, t0, ITRPT/STND, MASK se jen ukládají; periodický impuls a přerušení model nemá. */
        r->ce = v;
    } else {
        /* Bit TEST (výrobní test Epson) se jen ukládá a čte zpět, `[neověřeno]` jiný účinek. */
        apply_ctl(r, r->cd, v);
    }
}

uint8_t gide_rtc_peek(const st_GIDE_RTC *r, unsigned reg)
{
    st_GIDE_RTC tmp = *r;
    return gide_rtc_read(&tmp, reg);
}

bool gide_rtc_state_valid(const st_GIDE_RTC *r)
{
    for (int i = 0; i < GIDE_RTC_DIGITS; i++)
        if (r->digit[i] & ~k_digit_mask[i])
            return false;
    return !(r->cd & ~GIDE_RTC_D_HOLD) && r->ce <= 0x0F && r->cf <= 0x0F;
}
