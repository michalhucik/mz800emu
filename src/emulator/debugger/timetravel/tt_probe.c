/**
 * @file   tt_probe.c
 * @brief  Hledače zpětných příkazů (viz tt_probe.h).
 *
 * Bez závislosti na emulátoru: vstupem jsou jen hranice (st_TT_BOUNDARY),
 * takže se dají testovat syntetickým proudem (tests/debugger/test_tt_probe.c).
 */

#include <stdlib.h>
#include <string.h>

#include "tt_probe.h"


/** @brief Je bloková instrukce ED (druhý bajt) opakující se (LDIR, ..., OTDR)? */
static bool tt_probe_is_block_ed(uint8_t op2)
{
    switch (op2)
    {
        case 0xB0:
        case 0xB8:
        case 0xB1:
        case 0xB9:
        case 0xB2:
        case 0xBA:
        case 0xB3:
        case 0xBB:
            return true;
        default:
            return false;
    };
}


bool tt_probe_is_ret(const uint8_t *op)
{
    if (op[0] == 0xC9) return true;                  /* RET */
    if ((op[0] & 0xC7) == 0xC0) return true;         /* RET cc */
    if (op[0] == 0xED && (op[1] & 0xC7) == 0x45) return true; /* RETN a RETI (ED 45, 4D, 55, ...) */
    return false;
}


/** @brief Délka instrukce volání (CALL, CALL cc = 3, RST = 1), 0 = není volání. */
static unsigned tt_probe_call_len(const uint8_t *op)
{
    if (op[0] == 0xCD || (op[0] & 0xC7) == 0xC4) return 3;
    if ((op[0] & 0xC7) == 0xC7) return 1;
    return 0;
}


/** @brief Přidá událost volání; při plném zásobníku zahodí nejstarší. */
static void tt_probe_push(st_TT_PROBE *p, uint64_t step, uint16_t slot, uint16_t word, bool is_int)
{
    if (p->stack_len == TT_PROBE_STACK_MAX)
    {
        memmove(p->stack, p->stack + 1, (TT_PROBE_STACK_MAX - 1) * sizeof(p->stack[0]));
        p->stack_len--;
        p->flags |= TT_PROBE_F_STACK_OVERFLOW;
    };
    st_TT_CALL_EVENT *e = &p->stack[p->stack_len++];
    e->step = step;
    e->slot = slot;
    e->word = word;
    e->is_int = is_int;
}


/**
 * @brief Zpracuje krok z @p a do @p b: zneplatnění rámců a nové události volání.
 *
 * Rámec se zneplatní, když SP po kroku vystoupí nad jeho slot. Volání se
 * rozpozná z opkódu na @p a a poklesu SP; přijetí přerušení z rozdílu
 * čítače přijetí (slot = SP po kroku, slovo na něm = návratová adresa).
 */
static void tt_probe_step(st_TT_PROBE *p, const st_TT_BOUNDARY *a, const st_TT_BOUNDARY *b)
{
    while (p->stack_len && p->stack[p->stack_len - 1].slot < b->sp) p->stack_len--;
    const bool is_int = (b->acks != a->acks);
    const unsigned clen = tt_probe_call_len(a->op);
    const uint16_t call_sp = (uint16_t)(a->sp - 2u - (is_int ? 2u : 0u));
    if (clen && b->sp == call_sp)
    {
        tt_probe_push(p, a->step, (uint16_t)(a->sp - 2u), (uint16_t)(a->pc + clen), false);
    };
    if (is_int) tt_probe_push(p, a->step, b->sp, b->word_at_sp, true);
}


/** @brief Leží hranice v řadě @p s (SP == S v rozsahu, nebo hlubší SP)? */
static bool tt_probe_series_inside(const st_TT_PROBE *p, const st_TT_SERIES *s, const st_TT_BOUNDARY *b)
{
    if (b->sp < p->now.sp) return true;
    return b->sp == p->now.sp && b->pc >= s->lo && b->pc <= s->hi;
}


/** @brief Přidá hranici do sledování řady @p s. */
static void tt_probe_series_feed(st_TT_PROBE *p, st_TT_SERIES *s, const st_TT_BOUNDARY *b)
{
    if (!s->active) return;
    if (!tt_probe_series_inside(p, s, b))
    {
        s->open = false;
        s->broken = true;
        return;
    };
    if (!s->open)
    {
        s->open = true;
        s->have_first = false;
    };
    if (!s->have_first && b->sp == p->now.sp && b->pc == s->addr)
    {
        s->have_first = true;
        s->first_step = b->step;
    };
}


/**
 * @brief Konec úseku pro řadu: nejstarší kvalifikující hranice souvislé řady.
 * @return TT_PROBE_FOUND (kandidát v p->candidate), TT_PROBE_CONTINUE.
 */
static en_TT_PROBE_RESULT tt_probe_series_end(st_TT_PROBE *p, st_TT_SERIES *s)
{
    if (s->open && s->have_first)
    {
        s->have_carry = true;
        s->carry_step = s->first_step;
    };
    if (s->open && !s->broken) return TT_PROBE_CONTINUE; /* řada pokračuje do staršího úseku */
    p->candidate = s->carry_step;                         /* have_carry: prev v řadě vždy kvalifikuje */
    p->flags |= TT_PROBE_F_SERIES;
    return TT_PROBE_FOUND;
}


bool tt_probe_init(st_TT_PROBE *p, en_TT_PROBE_KIND kind, const st_TT_BOUNDARY *now, uint16_t addr,
                   const uint8_t *mem_at_p_minus2)
{
    memset(p, 0, sizeof(*p));
    p->kind = kind;
    p->now = *now;
    p->addr = addr;
    p->first_segment = true;
    p->stack = (st_TT_CALL_EVENT *)malloc(TT_PROBE_STACK_MAX * sizeof(st_TT_CALL_EVENT));
    if (!p->stack) return false;
    if (kind == TT_PROBE_OVER && mem_at_p_minus2)
    {
        const uint16_t at = (uint16_t)(now->pc - 2u);
        if (mem_at_p_minus2[0] == 0x10)
        {
            /* DJNZ e na P - 2: smyčka od cíle skoku po DJNZ */
            const uint16_t dest = (uint16_t)(now->pc + (int8_t)mem_at_p_minus2[1]);
            p->djnz.active = true;
            p->djnz.addr = at;
            p->djnz.lo = (dest < at) ? dest : at;
            p->djnz.hi = at;
        }
        else if (mem_at_p_minus2[0] == 0xED && tt_probe_is_block_ed(mem_at_p_minus2[1]))
        {
            p->block.active = true;
            p->block.addr = at;
            p->block.lo = at;
            p->block.hi = at;
        };
    };
    return true;
}


void tt_probe_free(st_TT_PROBE *p)
{
    free(p->stack);
    p->stack = NULL;
}


void tt_probe_segment_begin(st_TT_PROBE *p)
{
    p->have_last = false;
    p->have_seg_first = false;
    p->have_seg_maxsp = false;
    p->stack_len = 0;
    p->have_addr_match = false;
    for (st_TT_SERIES *s = &p->djnz; s; s = (s == &p->djnz) ? &p->block : NULL)
    {
        s->open = false;
        s->broken = false;
        s->have_first = false;
    };
}


void tt_probe_feed(st_TT_PROBE *p, const st_TT_BOUNDARY *b)
{
    if (p->have_last) tt_probe_step(p, &p->last, b);
    if (!p->have_seg_first)
    {
        p->seg_first = *b;
        p->have_seg_first = true;
    };
    if (!p->have_seg_maxsp || b->sp > p->seg_maxsp) p->seg_maxsp = b->sp;
    p->have_seg_maxsp = true;
    if (p->kind == TT_PROBE_ADDR && b->pc == p->addr)
    {
        p->have_addr_match = true;
        p->addr_match = b->step;
    };
    if (p->kind == TT_PROBE_OVER)
    {
        tt_probe_series_feed(p, &p->djnz, b);
        tt_probe_series_feed(p, &p->block, b);
    };
    p->last = *b;
    p->have_last = true;
}


/** @brief Nejnovější platná událost volání podle podmínky druhu; NULL = žádná. */
static const st_TT_CALL_EVENT *tt_probe_find_call(const st_TT_PROBE *p, bool ret_mode)
{
    for (uint32_t i = p->stack_len; i-- > 0;)
    {
        const st_TT_CALL_EVENT *e = &p->stack[i];
        if (p->newer_maxsp && e->slot < p->newer_maxsp) continue; /* novější úsek rámec opustil */
        if (ret_mode)
        {
            if (e->slot == (uint16_t)(p->now.sp - 2u) && e->word == p->now.pc) return e;
        }
        else if (e->slot >= p->now.sp)
        {
            return e;
        };
    };
    return NULL;
}


/** @brief Konec úseku: přenese nejvyšší SP úseku do novějších (pro starší úsek). */
static void tt_probe_carry_maxsp(st_TT_PROBE *p)
{
    if (p->have_seg_maxsp && p->seg_maxsp > p->newer_maxsp) p->newer_maxsp = p->seg_maxsp;
}


en_TT_PROBE_RESULT tt_probe_segment_end(st_TT_PROBE *p, const st_TT_BOUNDARY *end)
{
    const bool first = p->first_segment;
    p->first_segment = false;
    en_TT_PROBE_RESULT res = TT_PROBE_CONTINUE;

    if (p->kind == TT_PROBE_ADDR)
    {
        if (p->have_addr_match)
        {
            p->candidate = p->addr_match;
            return TT_PROBE_FOUND;
        };
        return TT_PROBE_CONTINUE;
    };

    if (p->kind == TT_PROBE_OVER && first)
    {
        if (!p->have_last) return TT_PROBE_NONE;
        p->prev = p->last;
        p->have_prev = true;
        const bool is_int = (end->acks != p->prev.acks);
        if (!is_int && tt_probe_is_ret(p->prev.op) && end->sp == (uint16_t)(p->prev.sp + 2u)
            && p->prev.word_at_sp == end->pc)
        {
            p->over_mode = TT_OVER_RET;
        }
        else if (!is_int && p->djnz.active && p->prev.pc == p->djnz.addr && p->prev.sp == end->sp)
        {
            p->over_mode = TT_OVER_DJNZ;
        }
        else if (!is_int && p->block.active && p->prev.pc == p->block.addr && p->prev.sp == end->sp)
        {
            p->over_mode = TT_OVER_BLOCK;
        }
        else
        {
            p->over_mode = TT_OVER_PLAIN;
            p->candidate = p->prev.step;
            p->flags |= TT_PROBE_F_PLAIN;
            return TT_PROBE_FOUND;
        };
    };

    if (p->kind == TT_PROBE_OVER && p->over_mode == TT_OVER_RET)
    {
        /* Zásobník se dotazuje před krokem do `end`: u prvního úseku je to
         * závěrečný návrat, který by hledaný rámec zneplatnil. */
        const st_TT_CALL_EVENT *e = tt_probe_find_call(p, true);
        if (!first && p->have_last) tt_probe_step(p, &p->last, end);
        if (!first) e = tt_probe_find_call(p, true);
        if (e)
        {
            p->candidate = e->step;
            p->flags |= e->is_int ? TT_PROBE_F_SKIPPED_INT : TT_PROBE_F_OVER_CALL;
            return TT_PROBE_FOUND;
        };
        tt_probe_carry_maxsp(p);
        if (p->newer_maxsp > (uint16_t)(p->now.sp - 2u)) res = TT_PROBE_NONE; /* rámec opuštěn v novějších úsecích */
    }
    else if (p->kind == TT_PROBE_OVER)
    {
        st_TT_SERIES *s = (p->over_mode == TT_OVER_DJNZ) ? &p->djnz : &p->block;
        res = tt_probe_series_end(p, s);
        if (res == TT_PROBE_FOUND) return res;
    }
    else
    {
        /* out: krok do `end` patří k úseku (u prvního úseku krok do `now`) */
        if (p->have_last) tt_probe_step(p, &p->last, end);
        const st_TT_CALL_EVENT *e = tt_probe_find_call(p, false);
        if (e)
        {
            p->candidate = e->step;
            if (e->is_int) p->flags |= TT_PROBE_F_SKIPPED_INT;
            return TT_PROBE_FOUND;
        };
        tt_probe_carry_maxsp(p);
    };

    if (res == TT_PROBE_NONE && p->kind == TT_PROBE_OVER && p->have_prev)
    {
        /* over bez rámce: obyčejný krok zpět */
        p->candidate = p->prev.step;
        p->flags |= TT_PROBE_F_PLAIN;
        return TT_PROBE_FOUND;
    };
    return res;
}


bool tt_probe_segment_first(const st_TT_PROBE *p, st_TT_BOUNDARY *out)
{
    if (!p->have_seg_first) return false;
    *out = p->seg_first;
    return true;
}


bool tt_probe_prev(const st_TT_PROBE *p, st_TT_BOUNDARY *out)
{
    if (!p->have_prev) return false;
    *out = p->prev;
    return true;
}


uint64_t tt_probe_candidate(const st_TT_PROBE *p)
{
    return p->candidate;
}


unsigned tt_probe_flags(const st_TT_PROBE *p)
{
    return p->flags;
}
