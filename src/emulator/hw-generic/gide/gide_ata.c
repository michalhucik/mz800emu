/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file gide_ata.c
 * @brief Model dvou disků ATA karty GIDE (registry, příkazy, adresace, přenos dat).
 *
 * Odkazy na články se týkají konceptu ATA-2, X3T10/0948D rev. 4c. Příkazy se provádějí
 * okamžitě: po zápisu příkazu je disk hned připraven (DRQ nebo konec), bez BSY.
 * Podporované příkazy: 10h až 1Fh RECALIBRATE (čl. 7.27), 20h/21h READ SECTORS,
 * 30h/31h WRITE SECTORS, 70h až 7Fh SEEK (čl. 7.28), 90h EXECUTE DEVICE DIAGNOSTIC
 * (čl. 7.13), 91h INITIALIZE DEVICE PARAMETERS, E7h FLUSH CACHE (rozšíření, v normě
 * není), ECh IDENTIFY DEVICE (čl. 7.15), EFh SET FEATURES (čl. 7.29). Ostatní = ABRT.
 */

#include "gide_ata.h"

#include <string.h>

/** @brief Počet slov v sektoru. */
#define SECTOR_WORDS (GIDE_SECTOR_SIZE / 2)
/** @brief Status připraveného disku bez chyby: DRDY | DSC. */
#define ST_READY (GIDE_ST_DRDY | GIDE_ST_DSC)
/** @brief Výchozí geometrie: počet hlav. */
#define DEF_HEADS 16
/** @brief Výchozí geometrie: sektorů na stopu. */
#define DEF_SPT 63
/** @brief Nejvyšší počet válců v IDENTIFY (slovo 1) a ve výchozí geometrii. */
#define DEF_MAX_CYLS 16383u

/**
 * @brief Je disk přítomný?
 * @param u Disk.
 * @return true, pokud má nenulový počet sektorů.
 */
static bool present(const st_GIDE_ATA_UNIT *u)
{
    return u->total_sectors != 0;
}

/**
 * @brief Vybraný disk, a pokud chybí, přítomný druhý disk (zdroj registrů 1 až 6).
 *
 * Čtení z druhého disku při chybějícím vybraném slavu odpovídá čl. 8.7; souměrný případ
 * (chybí master, slave je přítomný) je model [neověřeno]. Bez obou disků vracejí čtení
 * FFh, což je rovněž model [neověřeno].
 * @param a Kanál.
 * @return Disk nebo NULL, nejsou-li žádné disky.
 */
static const st_GIDE_ATA_UNIT *reg_unit(const st_GIDE_ATA *a)
{
    if (present(&a->unit[a->sel])) return &a->unit[a->sel];
    if (present(&a->unit[a->sel ^ 1])) return &a->unit[a->sel ^ 1];
    return NULL;
}

/**
 * @brief Vybraný disk, je-li přítomný.
 * @param a Kanál.
 * @return Disk nebo NULL, pokud vybraný disk chybí.
 */
static st_GIDE_ATA_UNIT *sel_unit(st_GIDE_ATA *a)
{
    return present(&a->unit[a->sel]) ? &a->unit[a->sel] : NULL;
}

/** @brief Je právě drženo SRST? */
static bool srst(const st_GIDE_ATA *a)
{
    return (a->devctl & GIDE_DEVCTL_SRST) != 0;
}

/**
 * @brief Zahodí rozpracovaný přenos disku bez zápisu a bez zásahu do registrů.
 * @param u Disk.
 */
static void discard_xfer(st_GIDE_ATA_UNIT *u)
{
    u->xfer = GIDE_XFER_NONE;
    u->identify = false;
    u->remaining = 0;
    u->word_pos = 0;
}

/**
 * @brief Nastaví výchozí geometrii 16 x 63, válce z kapacity (nejvýš 16383).
 * @param u Přítomný disk.
 */
static void default_geometry(st_GIDE_ATA_UNIT *u)
{
    uint32_t c = u->total_sectors / (DEF_HEADS * DEF_SPT);
    u->cyls = (uint16_t)(c > DEF_MAX_CYLS ? DEF_MAX_CYLS : c);
    u->heads = DEF_HEADS;
    u->spt = DEF_SPT;
}

/**
 * @brief Podpis po resetu nebo příkazu 90h (čl. 7.13): registry, Error 01h, status 50h.
 *
 * Geometrii a média nemění.
 * @param u Přítomný disk.
 */
static void signature(st_GIDE_ATA_UNIT *u)
{
    discard_xfer(u);
    u->error = 0x01;
    u->features = 0;
    u->count = 0x01;
    u->sector = 0x01;
    u->cyl_lo = 0;
    u->cyl_hi = 0;
    u->devhead = 0x00;
    u->status = ST_READY;
}

/** @brief Ukončí příkaz bez chyby (status DRDY | DSC, Error 0). */
static void done_ok(st_GIDE_ATA_UNIT *u)
{
    u->error = 0;
    u->status = ST_READY;
}

/** @brief Ukončí příkaz chybou: Error `err`, status DRDY | DSC | ERR, bez DRQ. */
static void done_err(st_GIDE_ATA_UNIT *u, uint8_t err)
{
    discard_xfer(u);
    u->error = err;
    u->status = ST_READY | GIDE_ST_ERR;
}

/**
 * @brief První neplatná adresa sektoru pro právě zvolený režim adresace.
 *
 * LBA: kapacita disku. CHS: `cyls * heads * spt`, nejvýš kapacita disku; sektory
 * za koncem posledního CHS válce (ocas disku) jsou dostupné jen přes LBA. Společné
 * pro začátek příkazu i pokračování vícesektorového přenosu.
 * @param u Přítomný disk.
 * @return Počet adresovatelných sektorů; platná je každá adresa menší než tato hodnota.
 */
static uint32_t end_lba(const st_GIDE_ATA_UNIT *u)
{
    if (u->devhead & GIDE_DH_LBA) return u->total_sectors;
    uint32_t g = (uint32_t)u->cyls * u->heads * u->spt;
    return g < u->total_sectors ? g : u->total_sectors;
}

/**
 * @brief Vypočte LBA z registrů podle režimu adresace.
 *
 * LBA: Device/Head 3-0 jsou bity 27-24. CHS: `(c * heads + h) * spt + s - 1`, platné pro
 * sektor 1 až `spt`, hlavu menší než `heads`, válec menší než `cyls`. V obou režimech
 * musí být výsledek menší než kapacita (CHS to splňuje z konstrukce geometrie).
 * @param u   Disk.
 * @param lba Výstup: adresa sektoru.
 * @return true, pokud adresa v registrech existuje.
 */
static bool address(const st_GIDE_ATA_UNIT *u, uint32_t *lba)
{
    if (u->devhead & GIDE_DH_LBA) {
        uint32_t l = ((uint32_t)(u->devhead & 0x0F) << 24) | ((uint32_t)u->cyl_hi << 16) |
                     ((uint32_t)u->cyl_lo << 8) | u->sector;
        *lba = l;
        return l < end_lba(u);
    }
    uint32_t c = ((uint32_t)u->cyl_hi << 8) | u->cyl_lo;
    uint32_t h = u->devhead & 0x0F;
    uint32_t s = u->sector;
    if (s < 1 || s > u->spt || h >= u->heads || c >= u->cyls) return false;
    uint32_t l = (c * u->heads + h) * u->spt + s - 1;
    *lba = l;
    return l < end_lba(u);
}

/**
 * @brief Zapíše LBA zpět do registrů adresy podle režimu adresace.
 * @param u   Disk.
 * @param lba Adresa sektoru (může být i za koncem disku).
 */
static void store_address(st_GIDE_ATA_UNIT *u, uint32_t lba)
{
    if (u->devhead & GIDE_DH_LBA) {
        u->sector = (uint8_t)lba;
        u->cyl_lo = (uint8_t)(lba >> 8);
        u->cyl_hi = (uint8_t)(lba >> 16);
        u->devhead = (uint8_t)((u->devhead & 0xF0) | ((lba >> 24) & 0x0F));
    } else {
        uint32_t spt = u->spt;
        uint32_t heads = u->heads;
        uint32_t c = lba / (spt * heads);
        u->sector = (uint8_t)(lba % spt + 1);
        u->devhead = (uint8_t)((u->devhead & 0xF0) | ((lba / spt) % heads));
        u->cyl_lo = (uint8_t)c;
        u->cyl_hi = (uint8_t)(c >> 8);
    }
}

/**
 * @brief Načte sektor `u->lba` do bufferu a nastaví DRQ; při chybě ukončí příkaz.
 *
 * Adresa mimo disk = IDNF, chyba úložiště (nebo chybějící volání) = UNC.
 * @param a   Kanál.
 * @param idx Číslo disku.
 * @return true, pokud je sektor načten a DRQ nastaveno.
 */
static bool load_sector(st_GIDE_ATA *a, int idx)
{
    st_GIDE_ATA_UNIT *u = &a->unit[idx];
    if (u->lba >= end_lba(u)) {
        done_err(u, GIDE_ERR_IDNF);
        return false;
    }
    if (!a->io.read || a->io.read(a->io.user, idx, u->lba, u->buf) != 0) {
        done_err(u, GIDE_ERR_UNC);
        return false;
    }
    u->word_pos = 0;
    u->status = ST_READY | GIDE_ST_DRQ;
    return true;
}

/**
 * @brief Posune přenos na další sektor po dokončení předchozího (společné pro čtení a zápis).
 *
 * Sníží počet zbývajících; po posledním sektoru nastaví Sector Count 0, vynuluje stav
 * přenosu (word_pos = 0) a ukončí příkaz. Jinak zvýší LBA a zapíše adresu a zbývající
 * počet do registrů. Platnost nové adresy tato funkce nekontroluje: provede ji
 * volající (@ref load_sector u čtení, @ref finish_out_sector u zápisu) proti
 * @ref end_lba a při překročení ukončí příkaz s IDNF.
 * @param a   Kanál.
 * @param idx Číslo disku.
 * @return true, pokud příkaz pokračuje dalším sektorem (adresa v registrech je již posunutá);
 *         false, pokud byl poslední sektor hotov.
 */
static bool next_sector(st_GIDE_ATA *a, int idx)
{
    st_GIDE_ATA_UNIT *u = &a->unit[idx];
    u->remaining--;
    if (u->remaining == 0) {
        u->count = 0;
        discard_xfer(u);
        done_ok(u);
        return false;
    }
    u->lba++;
    store_address(u, u->lba);
    u->count = (uint8_t)u->remaining;
    return true;
}

/**
 * @brief Dokončí sektor přenosu IN (po přečtení 256. slova).
 * @param a   Kanál.
 * @param idx Číslo disku.
 */
static void finish_in_sector(st_GIDE_ATA *a, int idx)
{
    st_GIDE_ATA_UNIT *u = &a->unit[idx];
    if (u->identify) {
        discard_xfer(u);
        done_ok(u);
        return;
    }
    if (next_sector(a, idx)) load_sector(a, idx);
}

/**
 * @brief Dokončí sektor přenosu OUT (po zapsání 256. slova): zapíše ho do úložiště.
 *
 * Chyba úložiště = UNC, Sector Count a adresa zůstanou u vadného sektoru.
 * @param a   Kanál.
 * @param idx Číslo disku.
 */
static void finish_out_sector(st_GIDE_ATA *a, int idx)
{
    st_GIDE_ATA_UNIT *u = &a->unit[idx];
    if (!a->io.write || a->io.write(a->io.user, idx, u->lba, u->buf) != 0) {
        done_err(u, GIDE_ERR_UNC);
        return;
    }
    if (next_sector(a, idx)) {
        if (u->lba >= end_lba(u)) {
            done_err(u, GIDE_ERR_IDNF);
            return;
        }
        u->word_pos = 0;
        u->status = ST_READY | GIDE_ST_DRQ;
    }
}

/**
 * @brief Uloží do bufferu IDENTIFY DEVICE (čl. 7.15, tab. 12).
 *
 * Texty mají první znak v horním bajtu slova a jsou doplněné mezerami.
 * @param u   Disk.
 * @param idx Číslo disku (do sériového čísla `GIDE-HDDn`).
 */
static void build_identify(st_GIDE_ATA_UNIT *u, int idx)
{
    uint16_t w[SECTOR_WORDS];
    memset(w, 0, sizeof(w));
    char serial[20], fw[8], model[40];
    memset(serial, ' ', sizeof(serial));
    memset(fw, ' ', sizeof(fw));
    memset(model, ' ', sizeof(model));
    memcpy(serial, "GIDE-HDD", 8);
    serial[8] = (char)('0' + idx);
    memcpy(fw, "1.0", 3);
    memcpy(model, "MZ800EMU GIDE DISK", 18);

    uint32_t c = u->total_sectors / (DEF_HEADS * DEF_SPT);
    w[0] = 0x0040;
    w[1] = (uint16_t)(c > DEF_MAX_CYLS ? DEF_MAX_CYLS : c);
    w[3] = DEF_HEADS;
    w[6] = DEF_SPT;
    for (int i = 0; i < 10; i++) w[10 + i] = (uint16_t)(((uint8_t)serial[2 * i] << 8) | (uint8_t)serial[2 * i + 1]);
    for (int i = 0; i < 4; i++) w[23 + i] = (uint16_t)(((uint8_t)fw[2 * i] << 8) | (uint8_t)fw[2 * i + 1]);
    for (int i = 0; i < 20; i++) w[27 + i] = (uint16_t)(((uint8_t)model[2 * i] << 8) | (uint8_t)model[2 * i + 1]);
    w[49] = 0x0200;
    w[53] = 0x0001;
    w[54] = u->cyls;
    w[55] = u->heads;
    w[56] = u->spt;
    uint32_t prod = (uint32_t)u->cyls * u->heads * u->spt;
    w[57] = (uint16_t)prod;
    w[58] = (uint16_t)(prod >> 16);
    w[60] = (uint16_t)u->total_sectors;
    w[61] = (uint16_t)(u->total_sectors >> 16);
    for (int i = 0; i < SECTOR_WORDS; i++) {
        u->buf[2 * i] = (uint8_t)w[i];
        u->buf[2 * i + 1] = (uint8_t)(w[i] >> 8);
    }
}

/**
 * @brief Provede příkaz na jednom disku.
 *
 * Rozpracovaný přenos se nejdřív zahodí (bez zápisu). Neznámý příkaz = ABRT.
 * @param a   Kanál.
 * @param idx Číslo disku (přítomného).
 * @param cmd Kód příkazu.
 */
static void exec_command(st_GIDE_ATA *a, int idx, uint8_t cmd)
{
    st_GIDE_ATA_UNIT *u = &a->unit[idx];
    uint32_t lba;
    discard_xfer(u);
    u->error = 0;

    if (cmd >= 0x10 && cmd <= 0x1F) {                 /* RECALIBRATE */
        bool lba_mode = (u->devhead & GIDE_DH_LBA) != 0;
        u->cyl_lo = 0;
        u->cyl_hi = 0;
        u->devhead &= 0xF0;
        u->sector = lba_mode ? 0 : 1;
        done_ok(u);
    } else if (cmd >= 0x70 && cmd <= 0x7F) {          /* SEEK */
        if (address(u, &lba)) done_ok(u);
        else done_err(u, GIDE_ERR_IDNF);
    } else if (cmd == 0x20 || cmd == 0x21) {          /* READ SECTORS */
        if (!address(u, &lba)) {
            done_err(u, GIDE_ERR_IDNF);
            return;
        }
        u->lba = lba;
        u->remaining = u->count ? u->count : 256;
        u->xfer = GIDE_XFER_IN;
        load_sector(a, idx);
    } else if (cmd == 0x30 || cmd == 0x31) {          /* WRITE SECTORS */
        if (u->readonly) {
            done_err(u, GIDE_ERR_ABRT);
            return;
        }
        if (!address(u, &lba)) {
            done_err(u, GIDE_ERR_IDNF);
            return;
        }
        u->lba = lba;
        u->remaining = u->count ? u->count : 256;
        u->xfer = GIDE_XFER_OUT;
        u->word_pos = 0;
        u->status = ST_READY | GIDE_ST_DRQ;
    } else if (cmd == 0x91) {                         /* INITIALIZE DEVICE PARAMETERS */
        if (u->count == 0) {
            done_err(u, GIDE_ERR_ABRT);
            return;
        }
        uint32_t heads = (uint32_t)(u->devhead & 0x0F) + 1;
        uint32_t c = u->total_sectors / (heads * u->count);
        u->spt = u->count;
        u->heads = (uint8_t)heads;
        u->cyls = (uint16_t)(c > 65535u ? 65535u : c);
        done_ok(u);
    } else if (cmd == 0xE7) {                         /* FLUSH CACHE (rozšíření) */
        done_ok(u);
    } else if (cmd == 0xEC) {                         /* IDENTIFY DEVICE */
        build_identify(u, idx);
        u->identify = true;
        u->remaining = 1;
        u->xfer = GIDE_XFER_IN;
        u->word_pos = 0;
        u->status = ST_READY | GIDE_ST_DRQ;
    } else if (cmd == 0xEF) {                         /* SET FEATURES */
        if (u->features == 0x03 && u->count == 0x00) done_ok(u);
        else done_err(u, GIDE_ERR_ABRT);
    } else {
        done_err(u, GIDE_ERR_ABRT);
    }
}

void gide_ata_init(st_GIDE_ATA *a, const st_GIDE_ATA_IO *io)
{
    memset(a, 0, sizeof(*a));
    if (io) a->io = *io;
}

void gide_ata_set_media(st_GIDE_ATA *a, int unit, uint32_t total_sectors, bool readonly)
{
    if (unit < 0 || unit >= GIDE_UNITS) return;
    st_GIDE_ATA_UNIT *u = &a->unit[unit];
    memset(u, 0, sizeof(*u));
    if (total_sectors < GIDE_MIN_SECTORS || total_sectors > GIDE_MAX_SECTORS) return;
    u->total_sectors = total_sectors;
    u->readonly = readonly;
    default_geometry(u);
    signature(u);
}

void gide_ata_reset(st_GIDE_ATA *a)
{
    a->devctl = 0;
    a->sel = 0;
    for (int i = 0; i < GIDE_UNITS; i++) {
        if (!present(&a->unit[i])) continue;
        default_geometry(&a->unit[i]);
        signature(&a->unit[i]);
    }
}

void gide_ata_forget_commands(st_GIDE_ATA *a)
{
    for (int i = 0; i < GIDE_UNITS; i++) {
        a->unit[i].cmd_seen = false;
        a->unit[i].last_cmd = 0;
    }
}

/**
 * @brief Zapamatuje si příkaz, který disk dostal (jen pro debugger).
 * @param u Přítomný disk.
 * @param v Příkaz.
 */
static void note_command(st_GIDE_ATA_UNIT *u, uint8_t v)
{
    u->cmd_seen = true;
    u->last_cmd = v;
}

void gide_ata_abort_transfer(st_GIDE_ATA *a, int unit)
{
    if (unit < 0 || unit >= GIDE_UNITS) return;
    st_GIDE_ATA_UNIT *u = &a->unit[unit];
    if (!present(u) || u->xfer == GIDE_XFER_NONE) return;
    done_err(u, GIDE_ERR_ABRT);
}

uint8_t gide_ata_get_altstatus(const st_GIDE_ATA *a)
{
    const st_GIDE_ATA_UNIT *r = reg_unit(a);
    if (!r) return 0xFF;                              /* bez disků: FFh [neověřeno: model] */
    const st_GIDE_ATA_UNIT *s = &a->unit[a->sel];
    if (!present(s)) return 0x00;
    return srst(a) ? GIDE_ST_BSY : s->status;
}

uint8_t gide_ata_get_reg(const st_GIDE_ATA *a, unsigned reg)
{
    if (reg < 1 || reg > 7) return 0xFF;
    if (reg == 7) return gide_ata_get_altstatus(a);
    const st_GIDE_ATA_UNIT *u = reg_unit(a);
    if (!u) return 0xFF; /* [neověřeno: model] */
    switch (reg) {
    case 1: return u->error;
    case 2: return u->count;
    case 3: return u->sector;
    case 4: return u->cyl_lo;
    case 5: return u->cyl_hi;
    default: return u->devhead;
    }
}

void gide_ata_set_reg(st_GIDE_ATA *a, unsigned reg, uint8_t v)
{
    if (reg < 1 || reg > 7) return;
    if (reg == 7) {
        if (srst(a)) return;
        if (v == 0x90) {                              /* diagnostika běží na obou discích (čl. 7.13) */
            for (int i = 0; i < GIDE_UNITS; i++) {
                if (!present(&a->unit[i])) continue;
                note_command(&a->unit[i], v);
                signature(&a->unit[i]);
            }
            a->sel = 0;
        } else if (sel_unit(a)) {
            note_command(sel_unit(a), v);
            exec_command(a, a->sel, v);
        }
        return;
    }
    if (reg == 6) a->sel = (v & GIDE_DH_DEV) ? 1 : 0;
    for (int i = 0; i < GIDE_UNITS; i++) {
        st_GIDE_ATA_UNIT *u = &a->unit[i];
        if (!present(u)) continue;
        switch (reg) {
        case 1: u->features = v; break;
        case 2: u->count = v; break;
        case 3: u->sector = v; break;
        case 4: u->cyl_lo = v; break;
        case 5: u->cyl_hi = v; break;
        default: u->devhead = v; break;
        }
    }
}

void gide_ata_set_devctl(st_GIDE_ATA *a, uint8_t v)
{
    bool was = srst(a);
    a->devctl = v;
    bool now = srst(a);
    if (now && !was) {
        for (int i = 0; i < GIDE_UNITS; i++)
            if (present(&a->unit[i])) discard_xfer(&a->unit[i]);
    } else if (!now && was) {
        for (int i = 0; i < GIDE_UNITS; i++)
        {
            if (!present(&a->unit[i])) continue;
            default_geometry(&a->unit[i]);
            signature(&a->unit[i]);
        }
        a->sel = 0;
    }
}

/**
 * @brief Disk, ze kterého se čtou nebo do kterého se zapisují data, s ohledem na SRST.
 * @param a Kanál.
 * @return Vybraný přítomný disk mimo SRST, jinak NULL.
 */
static const st_GIDE_ATA_UNIT *data_unit(const st_GIDE_ATA *a)
{
    if (srst(a) || !present(&a->unit[a->sel])) return NULL;
    return &a->unit[a->sel];
}

uint16_t gide_ata_peek_data(const st_GIDE_ATA *a)
{
    const st_GIDE_ATA_UNIT *u = data_unit(a);
    if (!u || u->xfer != GIDE_XFER_IN || !(u->status & GIDE_ST_DRQ)) return 0xFFFF; /* bez DRQ: FFFFh [neověřeno: model] */
    /* Maska: kopie stavu pořízená jiným vláknem (debugger) může zachytit pozici 256
     * těsně před dokončením sektoru. */
    unsigned i = 2u * (u->word_pos & (SECTOR_WORDS - 1));
    return (uint16_t)(u->buf[i] | (u->buf[i + 1] << 8));
}

uint16_t gide_ata_read_data(st_GIDE_ATA *a)
{
    uint16_t w = gide_ata_peek_data(a);
    st_GIDE_ATA_UNIT *u = data_unit(a) ? &a->unit[a->sel] : NULL;
    if (!u || u->xfer != GIDE_XFER_IN || !(u->status & GIDE_ST_DRQ)) return w;
    if (++u->word_pos >= SECTOR_WORDS) finish_in_sector(a, a->sel);
    return w;
}

void gide_ata_write_data(st_GIDE_ATA *a, uint16_t w)
{
    st_GIDE_ATA_UNIT *u = data_unit(a) ? &a->unit[a->sel] : NULL;
    if (!u || u->xfer != GIDE_XFER_OUT || !(u->status & GIDE_ST_DRQ)) return;
    u->buf[2 * u->word_pos] = (uint8_t)w;
    u->buf[2 * u->word_pos + 1] = (uint8_t)(w >> 8);
    if (++u->word_pos >= SECTOR_WORDS) finish_out_sector(a, a->sel);
}

/**
 * @brief Je geometrie výchozí, nebo taková, jakou nastaví příkaz 91h?
 * @param u Přítomný disk s platnou kapacitou.
 * @return true = hlavy a sektory v mezích a počet válců odpovídá kapacitě.
 */
static bool geometry_valid(const st_GIDE_ATA_UNIT *u)
{
    if (u->heads < 1 || u->heads > 16 || u->spt < 1) return false;
    uint32_t c = u->total_sectors / ((uint32_t)u->heads * u->spt);
    if (u->cyls == (c > 65535u ? 65535u : c)) return true;
    return u->heads == DEF_HEADS && u->spt == DEF_SPT && c > DEF_MAX_CYLS && u->cyls == DEF_MAX_CYLS;
}

/**
 * @brief Je stav rozpracovaného přenosu platný?
 * @param u    Přítomný disk.
 * @param held Je drženo SRST? Přenosy jsou pak zahozené, ale bit DRQ v registru zůstal.
 * @return true = platný stav.
 */
static bool transfer_valid(const st_GIDE_ATA_UNIT *u, bool held)
{
    const bool drq = (u->status & GIDE_ST_DRQ) != 0;
    if (u->xfer == GIDE_XFER_NONE)
        return !u->identify && u->remaining == 0 && u->word_pos == 0 && (held || !drq);
    if (u->xfer != GIDE_XFER_IN && u->xfer != GIDE_XFER_OUT) return false;
    if (held || !drq || u->word_pos >= SECTOR_WORDS) return false;
    if (u->identify) return u->xfer == GIDE_XFER_IN && u->remaining == 1;
    return u->remaining >= 1 && u->remaining <= 256 && u->lba < u->total_sectors;
}

bool gide_ata_state_valid(const st_GIDE_ATA *a)
{
    if (a->sel >= GIDE_UNITS) return false;
    for (int i = 0; i < GIDE_UNITS; i++) {
        const st_GIDE_ATA_UNIT *u = &a->unit[i];
        if (!present(u)) continue;
        if (u->total_sectors < GIDE_MIN_SECTORS || u->total_sectors > GIDE_MAX_SECTORS) return false;
        if (u->status & ~(ST_READY | GIDE_ST_DRQ | GIDE_ST_ERR)) return false;
        if (!geometry_valid(u) || !transfer_valid(u, srst(a))) return false;
    }
    return true;
}
