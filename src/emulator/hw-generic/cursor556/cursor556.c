/**
 * @file cursor556.c
 * @brief Model oscilátoru blikání kurzoru (obvod 556), viz cursor556.h.
 *
 * Stav se nedrží jako napětí, ale jako čas příštího překlopení. Převody mezi
 * časem na nabíjecí a vybíjecí křivce dává jediná funkce
 *
 *     g(u) = log2(3 - 2^(-u))
 *
 * kde u je čas v násobcích doby v nule (vybíjení) nebo v jedničce (nabíjení):
 *  - nulování po x násobku doby v jedničce (0 až 1): do náběhu zbývá
 *    g(x - 1) násobku doby v nule,
 *  - uvolnění nulování y násobků doby v nule po dosažení 1/3 Vcc: první doba
 *    v jedničce je delší o g(y) - 1 násobku.
 * Vztahy plynou z exponenciálního nabíjení a vybíjení mezi 1/3 a 2/3 Vcc
 * a na hodnotách součástek nezávisí. Funkce je v tabulce s pevnou řádovou
 * čárkou, aby výsledek nezávisel na matematické knihovně (záznamy a snapshoty
 * musí vyjít na všech systémech stejně).
 */

#include "cursor556.h"

/** @brief Počet dílků tabulky na jednotku u. */
#define CURSOR556_G_STEPS 16

/** @brief Nejmenší u v tabulce. */
#define CURSOR556_G_UMIN (-1)

/** @brief Počet položek tabulky (u od -1 do 7 včetně). */
#define CURSOR556_G_COUNT 129

/** @brief Jednička v pevné řádové čárce tabulky (Q16). */
#define CURSOR556_ONE 65536

/**
 * @brief Tabulka g(u) * 65536 pro u = -1 + i / 16, zaokrouhleno.
 *
 * g(-1) = 0, g(0) = 1. Za koncem tabulky (u > 7) se bere poslední hodnota;
 * limita log2(3) je o 0,4 % výš.
 */
static const uint32_t s_cursor556_g[CURSOR556_G_COUNT] = {
    0, 7695, 14520, 20624, 26121, 31102, 35637, 39786,
    43594, 47103, 50346, 53350, 56140, 58736, 61157, 63419,
    65536, 67519, 69380, 71129, 72773, 74322, 75781, 77158,
    78458, 79686, 80847, 81946, 82987, 83972, 84907, 85793,
    86634, 87432, 88190, 88911, 89596, 90247, 90866, 91455,
    92016, 92550, 93059, 93543, 94005, 94445, 94864, 95264,
    95645, 96009, 96356, 96687, 97003, 97305, 97593, 97867,
    98130, 98381, 98620, 98849, 99067, 99276, 99475, 99666,
    99848, 100022, 100189, 100348, 100500, 100645, 100784, 100917,
    101045, 101166, 101282, 101394, 101500, 101602, 101699, 101792,
    101882, 101967, 102048, 102126, 102201, 102273, 102341, 102406,
    102469, 102529, 102586, 102641, 102694, 102744, 102792, 102838,
    102882, 102924, 102965, 103003, 103040, 103076, 103110, 103142,
    103173, 103203, 103231, 103259, 103285, 103310, 103334, 103356,
    103378, 103399, 103419, 103439, 103457, 103475, 103492, 103508,
    103523, 103538, 103552, 103566, 103579, 103591, 103603, 103615,
    103626,
};

/**
 * @brief Převede mikrosekundy na takty GDG.
 *
 * @param us Doba v mikrosekundách.
 * @param ticks_per_sec Počet taktů GDG za sekundu.
 * @return Doba v taktech, nejméně 1.
 */
static uint64_t cursor556_us_to_ticks(uint32_t us, uint32_t ticks_per_sec)
{
    uint64_t t = ((uint64_t)us * ticks_per_sec) / 1000000u;
    return t ? t : 1;
}

/**
 * @brief Vrátí g(u) v Q16 pro u zadané v Q16 od začátku tabulky.
 *
 * @param pos_q16 (u + 1) * 65536, tedy vzdálenost od u = -1.
 * @return g(u) * 65536, lineárně interpolováno; za koncem tabulky poslední hodnota.
 */
static uint32_t cursor556_g(uint64_t pos_q16)
{
    uint64_t scaled = pos_q16 * CURSOR556_G_STEPS;
    uint64_t idx = scaled / CURSOR556_ONE;
    if (idx >= CURSOR556_G_COUNT - 1) return s_cursor556_g[CURSOR556_G_COUNT - 1];
    uint32_t frac = (uint32_t)(scaled % CURSOR556_ONE);
    uint32_t a = s_cursor556_g[idx];
    uint32_t b = s_cursor556_g[idx + 1];
    return a + (uint32_t)(((uint64_t)(b - a) * frac) / CURSOR556_ONE);
}

/**
 * @brief Inverze g pro hodnoty od 1 výš: vrátí u (Q16, u >= 0) s g(u) = value.
 *
 * @param value_q16 Hodnota g v Q16, nejméně 65536.
 * @return u * 65536; pro hodnotu nad koncem tabulky konec tabulky (u = 7).
 */
static uint64_t cursor556_g_inverse(uint32_t value_q16)
{
    const unsigned first = (unsigned)(-CURSOR556_G_UMIN) * CURSOR556_G_STEPS; /* index u = 0 */
    for (unsigned i = first; i < CURSOR556_G_COUNT - 1; i++)
    {
        uint32_t a = s_cursor556_g[i];
        uint32_t b = s_cursor556_g[i + 1];
        if (value_q16 <= b)
        {
            uint64_t frac = (b > a && value_q16 > a) ? ((uint64_t)(value_q16 - a) * CURSOR556_ONE) / (b - a) : 0;
            return (((uint64_t)(i - first)) * CURSOR556_ONE + frac) / CURSOR556_G_STEPS;
        }
    }
    return (uint64_t)(CURSOR556_G_COUNT - 1 - first) * CURSOR556_ONE / CURSOR556_G_STEPS;
}

/**
 * @brief Prodloužení první doby v jedničce po podbití 1/3 Vcc.
 *
 * @param under Doba, po kterou se kondenzátor vybíjel pod 1/3 Vcc, v taktech.
 * @param low Doba v nule v taktech.
 * @param high Doba v jedničce v taktech.
 * @return (g(under / low) - 1) * high; pro dlouhé podbití hodnota z konce tabulky.
 */
static uint64_t cursor556_recharge_extra(uint64_t under, uint64_t low, uint64_t high)
{
    const uint64_t max_under = low * (uint64_t)(CURSOR556_G_COUNT / CURSOR556_G_STEPS);
    if (under > max_under) under = max_under; /* dál už tabulka neroste, a součin nepřeteče */
    uint64_t y_q16 = (under * CURSOR556_ONE) / low;
    uint32_t g = cursor556_g(y_q16 + CURSOR556_ONE); /* u = y, tabulka začíná v u = -1 */
    return ((uint64_t)(g - CURSOR556_ONE) * high) / CURSOR556_ONE;
}

/**
 * @brief Posune stav oscilátoru v čase přes všechna samovolná překlopení.
 *
 * Při aktivním nulování se stav nemění (výstup drží nulu). Výstup naběhne,
 * až napětí klesne pod 1/3 Vcc, nejdřív ale CURSOR556_RISE_DELAY_US po
 * uvolnění nulování; doba v jedničce se prodlouží o dobíjení z podbití.
 * Dlouhý skok v čase se zkrátí o celé periody.
 *
 * @param s Stav oscilátoru (mění se).
 * @param now_ticks Cílový čas.
 * @param low Doba v nule v taktech.
 * @param high Doba v jedničce v taktech.
 * @param delay Zpoždění náběhu po uvolnění nulování v taktech.
 * @post Není-li nulování aktivní, leží příští překlopení za now_ticks.
 */
static void cursor556_advance(st_CURSOR556 *s, uint64_t now_ticks, uint64_t low, uint64_t high, uint64_t delay)
{
    if (s->reset) return;
    const uint64_t period = low + high;
    for (;;)
    {
        if (s->out)
        {
            if (now_ticks < s->flip_ticks) return;
            s->out = 0;
            s->flip_ticks += low;
        }
        else
        {
            uint64_t rise = s->release_ticks ? s->release_ticks + delay : 0;
            if (rise < s->flip_ticks) rise = s->flip_ticks;
            if (now_ticks < rise) return;
            s->out = 1;
            s->flip_ticks = rise + high + cursor556_recharge_extra(rise - s->flip_ticks, low, high);
        }
        /* Za prvním překlopením je běh pravidelný: celé periody lze přeskočit. */
        if (now_ticks >= s->flip_ticks) s->flip_ticks += ((now_ticks - s->flip_ticks) / period) * period;
    }
}

void cursor556_init(st_CURSOR556 *s, uint64_t now_ticks, uint32_t ticks_per_sec)
{
    s->out = 0;
    s->reset = 0;
    s->release_ticks = 0;
    s->flip_ticks = now_ticks + cursor556_us_to_ticks(CURSOR556_LOW_US, ticks_per_sec);
}

void cursor556_set_legacy(st_CURSOR556 *s, unsigned out)
{
    s->out = out ? 1 : 0;
    s->reset = 0;
    s->release_ticks = 0;
    s->flip_ticks = 0;
}

unsigned cursor556_peek(const st_CURSOR556 *s, uint64_t now_ticks, uint32_t ticks_per_sec)
{
    st_CURSOR556 copy = *s;
    cursor556_advance(&copy, now_ticks,
                      cursor556_us_to_ticks(CURSOR556_LOW_US, ticks_per_sec),
                      cursor556_us_to_ticks(CURSOR556_HIGH_US, ticks_per_sec),
                      cursor556_us_to_ticks(CURSOR556_RISE_DELAY_US, ticks_per_sec));
    return copy.out;
}

void cursor556_set_reset(st_CURSOR556 *s, uint64_t now_ticks, uint32_t ticks_per_sec, unsigned active)
{
    const uint64_t low = cursor556_us_to_ticks(CURSOR556_LOW_US, ticks_per_sec);
    const uint64_t high = cursor556_us_to_ticks(CURSOR556_HIGH_US, ticks_per_sec);

    const uint64_t delay = cursor556_us_to_ticks(CURSOR556_RISE_DELAY_US, ticks_per_sec);

    cursor556_advance(s, now_ticks, low, high, delay);

    if (active && !s->reset)
    {
        s->reset = 1;
        if (s->out)
        {
            /* Výstup byl v jedničce: zbývající doba nabíjení určí napětí
             * a z něj dobu vybíjení k 1/3 Vcc. */
            uint64_t remaining = s->flip_ticks - now_ticks; /* advance zaručil flip > now */
            s->out = 0;
            if (remaining <= high)
            {
                uint64_t x_q16 = ((high - remaining) * CURSOR556_ONE) / high;
                s->flip_ticks = now_ticks + ((uint64_t)cursor556_g(x_q16) * low) / CURSOR556_ONE;
            }
            else
            {
                /* Napětí je ještě pod 1/3 Vcc (dobíjení po dlouhém nulování):
                 * čas dosažení 1/3 Vcc na vybíjecí křivce leží v minulosti. */
                uint64_t extra_q16 = ((remaining - high) * CURSOR556_ONE) / high;
                uint64_t y_q16 = cursor556_g_inverse((uint32_t)(CURSOR556_ONE + extra_q16));
                uint64_t back = (y_q16 * low) / CURSOR556_ONE;
                s->flip_ticks = (back < now_ticks) ? now_ticks - back : 0;
            }
        }
    }
    else if (!active && s->reset)
    {
        /* Výstup nenaběhne hned: o náběhu rozhodne cursor556_advance() podle
         * času uvolnění a času dosažení 1/3 Vcc. */
        s->reset = 0;
        s->release_ticks = now_ticks ? now_ticks : 1; /* 0 znamená "žádné uvolnění" */
    }
}
