/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file gide_ata.h
 * @brief Model dvou disků ATA karty GIDE (registry, příkazy, adresace, přenos dat).
 *
 * Nejnižší vrstva karty GIDE. Modul nezná emulátor, nemá globální proměnné ani čas:
 * každý příkaz se provede okamžitě (disk je hned připravený). Úložiště obsluhují
 * zpětná volání (@ref st_GIDE_ATA_IO) po celých sektorech. Veškerý stav je ve struktuře
 * @ref st_GIDE_ATA, aby ho šlo uložit do snapshotu.
 *
 * Hodnoty vycházejí z konceptu ATA-2, X3T10/0948D rev. 4c (dále jen "norma"); odkazy
 * na články jsou čísla článků této normy. Vlastní volby bez dokladu jsou označeny
 * `[neověřeno]`.
 *
 * Registry se adresují číslem 1 až 7 (offset v bloku příkazů ATA): 1 = Error / Features,
 * 2 = Sector Count, 3 = Sector Number, 4 = Cylinder Low, 5 = Cylinder High,
 * 6 = Device/Head, 7 = Status / Command. Datový registr (offset 0) má vlastní funkce.
 */
#ifndef GIDE_ATA_H
#define GIDE_ATA_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Počet disků na kanálu (master a slave). */
#define GIDE_UNITS 2
/** @brief Velikost sektoru v bajtech. */
#define GIDE_SECTOR_SIZE 512
/** @brief Nejmenší podporovaný disk: 1 válec 16 x 63 sektorů. */
#define GIDE_MIN_SECTORS 1008u
/** @brief Největší podporovaný disk: rozsah LBA28. */
#define GIDE_MAX_SECTORS 0x10000000u

/** @brief Bit Status BSY: disk je zaneprázdněn (platí při SRST, čl. 6.2.12). */
#define GIDE_ST_BSY 0x80u
/** @brief Bit Status DRDY: disk je připraven přijmout příkaz. */
#define GIDE_ST_DRDY 0x40u
/** @brief Bit Status DSC: hlavy jsou na stopě (model: vždy 1 u připraveného disku). */
#define GIDE_ST_DSC 0x10u
/** @brief Bit Status DRQ: disk čeká na přenos slova dat. */
#define GIDE_ST_DRQ 0x08u
/** @brief Bit Status ERR: poslední příkaz skončil chybou, viz registr Error. */
#define GIDE_ST_ERR 0x01u

/** @brief Bit Error UNC: neopravitelná chyba dat (chyba úložiště hostitele). */
#define GIDE_ERR_UNC 0x40u
/** @brief Bit Error IDNF: adresa sektoru neexistuje. */
#define GIDE_ERR_IDNF 0x10u
/** @brief Bit Error ABRT: příkaz zamítnut nebo přerušen. */
#define GIDE_ERR_ABRT 0x04u

/** @brief Bit Device Control SRST: softwarový reset obou disků, dokud trvá (čl. 6.2.6). */
#define GIDE_DEVCTL_SRST 0x04u
/** @brief Bit Device Control nIEN: 1 = přerušení disku zakázané (čl. 6.2.6); karta ho nepoužívá. */
#define GIDE_DEVCTL_NIEN 0x02u
/** @brief Bit Device/Head L: adresace LBA (jinak CHS). */
#define GIDE_DH_LBA 0x40u
/** @brief Bit Device/Head DEV: výběr disku (0 = master, 1 = slave). */
#define GIDE_DH_DEV 0x10u

/**
 * @brief Zpětná volání úložiště disků; práce po celých sektorech.
 *
 * Volání jsou synchronní. `buf` má vždy @ref GIDE_SECTOR_SIZE bajtů. Chybějící
 * (NULL) volání se chová jako chyba úložiště.
 */
typedef struct st_GIDE_ATA_IO {
    /** Přečte sektor `lba` disku `unit` do `buf`; vrací 0 = v pořádku, jinak chyba. */
    int (*read)(void *user, int unit, uint32_t lba, uint8_t *buf);
    /** Zapíše sektor `lba` disku `unit` z `buf`; vrací 0 = v pořádku, jinak chyba. */
    int (*write)(void *user, int unit, uint32_t lba, const uint8_t *buf);
    /** Libovolný ukazatel, předává se do obou volání. */
    void *user;
} st_GIDE_ATA_IO;

/** @brief Směr probíhajícího přenosu dat. */
typedef enum en_GIDE_XFER {
    GIDE_XFER_NONE, /**< Žádný přenos. */
    GIDE_XFER_IN,   /**< Disk -> hostitel (čtení sektorů, IDENTIFY). */
    GIDE_XFER_OUT   /**< Hostitel -> disk (zápis sektorů). */
} en_GIDE_XFER;

/**
 * @brief Stav jednoho disku ATA.
 *
 * Invarianty: `total_sectors == 0` znamená, že disk chybí (ostatní členy pak jsou
 * nulové a nepoužívají se); jinak platí `GIDE_MIN_SECTORS <= total_sectors <=
 * GIDE_MAX_SECTORS`, `heads >= 1`, `spt >= 1`. `word_pos < 256`. Při `xfer != NONE`
 * a bitu DRQ ve `status` obsahuje `buf` právě přenášený sektor.
 *
 * `cmd_seen` a `last_cmd` jsou jen údaj pro debugger. Na chování disku nemají vliv a nejsou
 * ve snapshotu, v otisku stroje ani v záznamu vstupů; po načtení snapshotu proto příkaz není
 * známý. Maže je vložení disku a vypnutí karty (@ref gide_ata_forget_commands), RESET stroje
 * ani SRST ne.
 */
typedef struct st_GIDE_ATA_UNIT {
    uint32_t total_sectors; /**< Počet sektorů disku; 0 = disk chybí. */
    bool readonly;          /**< Disk je jen pro čtení (zápis končí ABRT). */
    uint8_t error;          /**< Registr Error. */
    uint8_t features;       /**< Registr Features (zápis na offsetu 1). */
    uint8_t count;          /**< Registr Sector Count. */
    uint8_t sector;         /**< Registr Sector Number. */
    uint8_t cyl_lo;         /**< Registr Cylinder Low. */
    uint8_t cyl_hi;         /**< Registr Cylinder High. */
    uint8_t devhead;        /**< Registr Device/Head (uložený tak, jak byl zapsán). */
    uint8_t status;         /**< Registr Status (bez vlivu SRST, ten se přidává při čtení). */
    uint16_t cyls;          /**< Současná geometrie: počet válců. */
    uint8_t heads;          /**< Současná geometrie: počet hlav (1 až 16). */
    uint8_t spt;            /**< Současná geometrie: sektorů na stopu. */
    en_GIDE_XFER xfer;      /**< Směr rozpracovaného přenosu. */
    bool identify;          /**< Přenos IN je IDENTIFY: po jednom sektoru končí, bez pokračování. */
    uint16_t remaining;     /**< Zbývá sektorů (1 až 256) včetně právě přenášeného. */
    uint32_t lba;           /**< LBA právě přenášeného sektoru. */
    uint16_t word_pos;      /**< Pozice dalšího slova v `buf`, 0 až 255. */
    bool cmd_seen;          /**< Platí `last_cmd`? (viz popis struktury) */
    uint8_t last_cmd;       /**< Poslední příkaz zapsaný do registru Command; 00h bez `cmd_seen`. */
    uint8_t buf[GIDE_SECTOR_SIZE]; /**< Sektorový buffer přenosu. */
} st_GIDE_ATA_UNIT;

/**
 * @brief Kanál ATA se dvěma disky.
 *
 * Zápis do registrů 1 až 6 dostanou oba připojené disky; výběr určuje `sel`.
 * Vlastnictví: struktura vlastní stav všech disků, úložiště patří hostiteli.
 */
typedef struct st_GIDE_ATA {
    st_GIDE_ATA_UNIT unit[GIDE_UNITS]; /**< Disky 0 (master) a 1 (slave). */
    uint8_t devctl;                    /**< Registr Device Control (bit SRST, nIEN). */
    uint8_t sel;                       /**< Vybraný disk: bit DEV posledního zápisu do registru 6 (0 nebo 1). */
    st_GIDE_ATA_IO io;                 /**< Zpětná volání úložiště. */
} st_GIDE_ATA;

/**
 * @brief Inicializuje kanál: oba disky chybí, stav po resetu.
 * @param a  Kanál (přepíše se celý).
 * @param io Zpětná volání úložiště (kopíruje se); NULL = všechna volání selhávají.
 */
void gide_ata_init(st_GIDE_ATA *a, const st_GIDE_ATA_IO *io);

/**
 * @brief Vloží nebo vyjme disk; disk se přitom celý vrátí do stavu po zapnutí.
 *
 * Zahodí rozpracovaný přenos tohoto disku (bez zápisu), nastaví podpis a výchozí
 * geometrii 16 x 63. Druhý disk a výběr disku se nemění.
 * @param a             Kanál.
 * @param unit          Číslo disku 0 nebo 1; jiné číslo se ignoruje.
 * @param total_sectors Počet sektorů; 0 = disk vyjmout. Hodnota mimo rozsah
 *                      @ref GIDE_MIN_SECTORS až @ref GIDE_MAX_SECTORS se bere jako vyjmutí
 *                      (volající ji má ověřit sám) [neověřeno: vlastní volba].
 * @param readonly      Disk jen pro čtení.
 */
void gide_ata_set_media(st_GIDE_ATA *a, int unit, uint32_t total_sectors, bool readonly);

/**
 * @brief Reset stroje: oba přítomné disky do stavu po zapnutí.
 *
 * Zahodí přenosy bez zápisu, vynuluje Device Control i výběr disku (master),
 * obnoví podpis a výchozí geometrii. Média zůstávají.
 * @param a Kanál.
 */
void gide_ata_reset(st_GIDE_ATA *a);

/**
 * @brief Zapomene poslední příkazy obou disků (vypnutí a zapnutí karty); nic jiného nemění.
 * @param a Kanál.
 */
void gide_ata_forget_commands(st_GIDE_ATA *a);

/**
 * @brief Zahodí rozpracovaný přenos disku a nahlásí ABRT.
 *
 * Bez přenosu v běhu nedělá nic. Rozpracovaný zápis se nezapíše.
 * @param a    Kanál.
 * @param unit Číslo disku; neplatné se ignoruje.
 */
void gide_ata_abort_transfer(st_GIDE_ATA *a, int unit);

/**
 * @brief Přečte registr 1 až 7 bez vedlejších účinků.
 *
 * Registry 1 až 6 vrací vybraný disk; chybí-li, vrací je přítomný druhý disk.
 * Registr 7 (Status) vrací 00h, chybí-li vybraný disk, a 80h při SRST. Bez obou
 * disků a pro registr mimo 1 až 7 se vrací FFh [neověřeno: model, norma sběrnici bez disku nepopisuje].
 * Chybí-li vybraný master a slave je přítomný, vrací registry slave (souměrně k čl. 8.7) [neověřeno: model].
 * @param a   Kanál.
 * @param reg Číslo registru.
 * @return Hodnota registru.
 */
uint8_t gide_ata_get_reg(const st_GIDE_ATA *a, unsigned reg);

/**
 * @brief Zapíše registr 1 až 7.
 *
 * Registry 1 až 6 dostanou všechny přítomné disky (registr 6 navíc určí vybraný
 * disk). Zápis registru 7 spustí příkaz na vybraném disku (90h na obou); při SRST
 * a bez vybraného disku se ignoruje. Rozpracovaný přenos se novým příkazem zahodí.
 * Disk, který příkaz dostal, si ho pamatuje v `last_cmd` (i když ho odmítne).
 * @param a   Kanál.
 * @param reg Číslo registru; jiné než 1 až 7 se ignoruje.
 * @param v   Hodnota.
 */
void gide_ata_set_reg(st_GIDE_ATA *a, unsigned reg, uint8_t v);

/**
 * @brief Alternate Status: totéž co Status, bez vedlejších účinků.
 * @param a Kanál.
 * @return Status vybraného disku (viz @ref gide_ata_get_reg), FFh bez disků [neověřeno: model].
 */
uint8_t gide_ata_get_altstatus(const st_GIDE_ATA *a);

/**
 * @brief Zapíše Device Control.
 *
 * Náběžná hrana SRST zahodí přenosy (bez zápisu). Sestupná hrana vrátí přítomné disky
 * do stavu po resetu: podpis, výchozí geometrie 16 x 63 (čl. 7.2: po resetu zařízení
 * přejde na výchozí translaci) a výběr disku 0 (čl. 6.1: DEV = 0). Příkaz 90h naopak
 * současnou geometrii zachová.
 * @param a Kanál.
 * @param v Hodnota.
 */
void gide_ata_set_devctl(st_GIDE_ATA *a, uint8_t v);

/**
 * @brief Přečte datové slovo vybraného disku a posune pozici.
 *
 * Po posledním slově sektoru se načte další sektor nebo přenos skončí.
 * @param a Kanál.
 * @return Slovo; FFFFh, pokud disk nepřenáší data (není DRQ) [neověřeno: model].
 */
uint16_t gide_ata_read_data(st_GIDE_ATA *a);

/**
 * @brief Vrátí slovo, které vrátí příští @ref gide_ata_read_data, bez vedlejších účinků.
 * @param a Kanál.
 * @return Slovo; FFFFh, pokud disk nepřenáší data [neověřeno: model].
 */
uint16_t gide_ata_peek_data(const st_GIDE_ATA *a);

/**
 * @brief Zapíše datové slovo vybraného disku.
 *
 * Po 256. slovu se sektor zapíše přes zpětné volání. Bez přenosu OUT (bez DRQ)
 * nemá žádný účinek.
 * @param a Kanál.
 * @param w Slovo.
 */
void gide_ata_write_data(st_GIDE_ATA *a, uint16_t w);

/**
 * @brief Je stav kanálu takový, do jakého se model může dostat? (kontrola snapshotu)
 *
 * Ověřuje invarianty, na které se ostatní funkce spoléhají: kapacitu, geometrii odvozenou
 * z kapacity, pozici v bufferu, adresu a počet sektorů rozpracovaného přenosu, souhlas bitu
 * DRQ s přenosem. U chybějícího disku se ostatní členy nekontrolují. Registry adresy
 * a obsah bufferu smějí být jakékoli.
 * @param a Kanál.
 * @return true = platný stav.
 */
bool gide_ata_state_valid(const st_GIDE_ATA *a);

#ifdef __cplusplus
}
#endif

#endif /* GIDE_ATA_H */
