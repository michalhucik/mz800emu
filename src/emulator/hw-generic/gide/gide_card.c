/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file gide_card.c
 * @brief Karta GIDE: dekodér offsetu, fáze LH a záchytné registry IC3 a IC4.
 *
 * Popis offsetů a modelových voleb viz gide_card.h. Datový registr (offset 8) se čte
 * a zapisuje po bajtech: slovo se z disku čte při prvním bajtu (fáze 0) a na disk se
 * zapíše při druhém bajtu (fáze 1). Změna směru uprostřed slova plyne z rovnic GAL:
 * po čtení a zápisu jde na disk dolní bajt přečteného slova s novým horním bajtem,
 * po zápisu a čtení se vrací nebuzená sběrnice disku (model: FFh [neověřeno]).
 */
#include "gide_card.h"

/** @brief Hodnota nebuzené sběrnice disku a záchytů po zapnutí (model) [neověřeno]. */
#define IDLE_DISK_BUS 0xFFu

/**
 * @brief Uloží výstupní masku, pokud ji volající chce.
 * @param driven Cíl nebo NULL.
 * @param mask   Maska buzených bitů.
 */
static void set_driven(uint8_t *driven, uint8_t mask)
{
    if (driven)
        *driven = mask;
}

void gide_card_init(st_GIDE_CARD *c, const st_GIDE_ATA_IO *io, gide_rtc_now_cb now, void *user)
{
    gide_ata_init(&c->ata, io);
    gide_rtc_init(&c->rtc, now, user);
    gide_card_power_on(c);
}

void gide_card_power_on(st_GIDE_CARD *c)
{
    c->phase = 0;
    c->latch_lo = IDLE_DISK_BUS;
    c->latch_hi = IDLE_DISK_BUS;
    gide_ata_reset(&c->ata);
    gide_ata_forget_commands(&c->ata);
}

void gide_card_reset(st_GIDE_CARD *c)
{
    gide_ata_reset(&c->ata);
    gide_rtc_reset(&c->rtc);
}

bool gide_card_write(st_GIDE_CARD *c, uint16_t addr, uint8_t v)
{
    unsigned off = addr & 0x0Fu;
    if (off < 5)
        return false;
    if (off == 5) {
        gide_rtc_write(&c->rtc, (addr >> 8) & 0x0Fu, v);
        return true;
    }
    if (off == 6) {
        gide_ata_set_devctl(&c->ata, v);
        return true;
    }
    if (off == 7)
        return true;
    if (off == 8) {
        if (c->phase == 0) {
            c->latch_lo = v;
            c->latch_hi = IDLE_DISK_BUS;
            c->phase = 1;
        } else {
            gide_ata_write_data(&c->ata, (uint16_t)(c->latch_lo | ((uint16_t)v << 8)));
            c->phase = 0;
        }
        return true;
    }
    c->phase = 0;
    gide_ata_set_reg(&c->ata, off - 8, v);
    return true;
}

uint8_t gide_card_peek(const st_GIDE_CARD *c, uint16_t addr, uint8_t idle, uint8_t *driven)
{
    unsigned off = addr & 0x0Fu;
    if (off < 8) {
        if (off == 5) {
            set_driven(driven, 0x0F);
            return (uint8_t)((idle & 0xF0u) | (gide_rtc_peek(&c->rtc, (addr >> 8) & 0x0Fu) & 0x0Fu));
        }
        if (off == 6) {
            set_driven(driven, 0xFF);
            return gide_ata_get_altstatus(&c->ata);
        }
        if (off == 7) {
            set_driven(driven, 0xFF);
            return 0xFF; /* Drive Address: norma doporučuje, aby disk neodpovídal (tab. 7, pozn. 1) */
        }
        set_driven(driven, 0x00);
        return idle;
    }
    set_driven(driven, 0xFF);
    if (off == 8)
        return c->phase == 0 ? (uint8_t)(gide_ata_peek_data(&c->ata) & 0xFF) : c->latch_hi;
    return gide_ata_get_reg(&c->ata, off - 8);
}

uint8_t gide_card_read(st_GIDE_CARD *c, uint16_t addr, uint8_t idle, uint8_t *driven)
{
    unsigned off = addr & 0x0Fu;
    if (off == 5) {
        /* Čas zdroje se zjišťuje právě jednou: hodnota je z téhož čtení, které posune RTC. */
        set_driven(driven, 0x0F);
        return (uint8_t)((idle & 0xF0u) | (gide_rtc_read(&c->rtc, (addr >> 8) & 0x0Fu) & 0x0Fu));
    }
    uint8_t v = gide_card_peek(c, addr, idle, driven); /* hodnota a maska jsou společné s peek */
    if (off == 8) {
        if (c->phase == 0) {
            uint16_t w = gide_ata_read_data(&c->ata);
            c->latch_lo = (uint8_t)(w & 0xFF);
            c->latch_hi = (uint8_t)(w >> 8);
            c->phase = 1;
        } else {
            c->phase = 0;
        }
    } else if (off > 8) {
        c->phase = 0;
    }
    return v;
}

bool gide_card_state_valid(const st_GIDE_CARD *c)
{
    return c->phase <= 1 && gide_ata_state_valid(&c->ata) && gide_rtc_state_valid(&c->rtc);
}
