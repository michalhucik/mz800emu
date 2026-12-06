/*
 * File:   romdisk_image.h
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * ----------------------------- License -------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * ---------------------------------------------------------------------------
 */

/**
 * @file romdisk_image.h
 * @brief Obraz ROM disku: převod MZF na obraz s hlavičkou SRAM (i s naším zavaděčem) a rozbor, zda ho IPL zavede (plán R2 až R4).
 *
 * Čisté funkce nad bajty (bez globálního stavu), aby šly testovat bez
 * emulátoru. Formát hlavičky SRAM je z báze (`hw/22-ramdisk.md`, oddíl
 * "Hlavička v SRAM"): 9 bajtů FSIZE, FSTRT, FEXEC, součet dat (16 bitů)
 * a součet hlavičky (1 bajt), hned za nimi data.
 *
 * Všechna omezení jsou z komentovaného výpisu horního monitoru
 * (`ROM/komentovany-vypis/horni_monitor_E000-F3FF.txt` v bázi, čísla řádků
 * výpisu):
 * - `@???RD` (0E7BAh, ř. 1459 až 1489) najde kazetu jen s bajtem 0 = 0A5h:
 *   zapíše 0A5h na pozici 0 a čte ho zpět; ROM zápis nevezme.
 * - `JE729` (0E729h, ř. 1367 až 1386) sečte jedničkové bity bajtů 0 až 7
 *   do registru D (8 bitů) a srovná je s bajtem 8.
 * - `@RDLOAD` (0E6DAh, ř. 1296 až 1320) načte 9 bajtů hlavičky na 1102h
 *   a data vždy na 1200h (MGBASE): nejdřív FSIZE mod 256 bajtů, pak bloky
 *   po 256 bajtech smyčkou `DEC D` / `JP P` (0E6F8h, 0E6F9h). Smyčka běží,
 *   dokud je D po snížení v rozsahu 00h až 7Fh, takže s horním bajtem
 *   FSIZE nad 80h nenačte žádný celý blok. Pak spočítá `@RDCRC` (0E70Eh,
 *   ř. 1335 až 1355: počet jedničkových bitů v HL, 16 bitů) a srovná ho
 *   s bajty 6 a 7.
 * - `]GOPGM` (0ECFCh, ř. 2328 až 2380) program z 1200h přesune na FSTRT
 *   (LDIR pod 1200h, LDDR nad 1200h, překryv ošetřený) a skočí na FEXEC.
 *   Dolní RAM (OUT 0E0h) namapuje, jen když jsou FSTRT i FEXEC 0 (příznak Z
 *   je OR všech čtyř bajtů, ř. 2340 až 2354; komentář výpisu mluví jen
 *   o zaváděcí adrese).
 * - IPL (0E813h, ř. 1589 až 1591 a 1629 až 1636) zkouší řadič FDC
 *   (`@???FD` 0E8D5h) dřív než ROM disk (`IPLRD` 0E8F2h); s nalezeným
 *   řadičem k ROM disku nedojde (en_ROMDISK_FDC, plán R3).
 * - IPL (0E813h, ř. 1513 až 1582) běží v režimu MZ-700 (DMD = 08h), po
 *   `OUT (0E4h)` a `IN (0E1h)`: 1000h až 0CFFFh je RAM, 0D000h VRAM.
 *   `]GOPGM` v poloze přepínače MZ-800 přepne DMD na 0 až před přesunem.
 *
 * ## MZF s naším zavaděčem (plán R4, volba uživatele)
 *
 * Obraz = hlavička SRAM + zavaděč (romdisk_loader.asm, FSIZE 0A5h) +
 * hlavička MZF (128 B) + tělo MZF. IPL zavede a spustí jen zavaděč
 * (`@RDLOAD`, `]GORD`, `]GOPGM`); zavaděč čte dál z datového portu (ukazatel
 * stojí za jeho daty) hlavičku MZF na 10F0h a tělo přímo na FSTRT a skočí na
 * FEXEC se stavem jako po zavedení z kazety (popis v romdisk_loader.asm).
 * Mez `@RDLOAD` 80A5h tak platí jen pro zavaděč. Zavaděč leží na 1200h, nebo
 * když tam zasahuje tělo, na 0CF5Bh až 0CFFFh (ROMDISK_LOADER_ADDR_LOW,
 * ROMDISK_LOADER_ADDR_HIGH): mimo hlavičku 10F0h až 116Fh, mimo zásobník IPL
 * (pod 10F0h) a pracovní oblast monitoru 1000h až 11FFh, kterou program
 * z kazety dostává nastavenou.
 */

#ifndef ROMDISK_IMAGE_H
#define ROMDISK_IMAGE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>


    /** @brief Délka hlavičky SRAM v bajtech (FSIZE, FSTRT, FEXEC, součet dat, součet hlavičky). */
#define ROMDISK_SRAM_HEADER_SIZE    9u
    /** @brief Bajt 0 obrazu, se kterým `@???RD` kazetu najde (FSIZE mod 256). */
#define ROMDISK_SRAM_BYTE0          0xA5u
    /** @brief Kam `@RDLOAD` načítá data (MGBASE). */
#define ROMDISK_IPL_MGBASE          0x1200u
    /** @brief Nejvyšší horní bajt FSIZE, se kterým `@RDLOAD` načte všechna data (smyčka `DEC D` / `JP P`). */
#define ROMDISK_IPL_FSIZE_HI_MAX    0x80u
    /** @brief Nejdelší FSIZE s dolním bajtem 0A5h, které `@RDLOAD` načte celé (80A5h). */
#define ROMDISK_IPL_FSIZE_MAX       ( ( ROMDISK_IPL_FSIZE_HI_MAX << 8 ) | ROMDISK_SRAM_BYTE0 )
    /** @brief Nejnižší FSTRT mimo dolní ROM (0000h až 0FFFh je při `]GOPGM` ROM, kromě FSTRT = FEXEC = 0). */
#define ROMDISK_MZF_FSTRT_MIN       0x1000u
    /** @brief Konec RAM pro program: FSTRT + FSIZE nejvýš sem (0D000h je v režimu MZ-700 VRAM). */
#define ROMDISK_MZF_END_MAX         0xD000u
    /** @brief Velikost hlavičky MZF (shodná s MZF_HEADER_SIZE knihovny mzf). */
#define ROMDISK_MZF_HEADER_SIZE     128u
    /** @brief Délka kódu zavaděče MZF v bajtech (romdisk_loader.asm, pasmo 0.5.5). */
#define ROMDISK_LOADER_CODE_SIZE    99u
    /** @brief FSIZE zavaděče v hlavičce SRAM: kód a výplň 00h do dolního bajtu 0A5h. */
#define ROMDISK_LOADER_FSIZE        ( (uint16_t) ROMDISK_SRAM_BYTE0 )
    /** @brief Kam zavaděč přednostně leží: na 1200h, kam ho `@RDLOAD` načte (`]GOPGM` ho kopíruje sám na sebe). */
#define ROMDISK_LOADER_ADDR_LOW     0x1200u
    /** @brief Náhradní místo zavaděče, když tělo zasahuje do 1200h až 12A4h: 0CF5Bh, těsně pod 0D000h. */
#define ROMDISK_LOADER_ADDR_HIGH    ( ROMDISK_MZF_END_MAX - ROMDISK_LOADER_FSIZE )
    /** @brief Offset bajtu portu (báze + 1) v kódu zavaděče, `LD C,0F9h` před čtením hlavičky MZF. */
#define ROMDISK_LOADER_PORT_OFS1    2u
    /** @brief Offset bajtu portu (báze + 1) v kódu zavaděče, `LD C,0F9h` před čtením těla. */
#define ROMDISK_LOADER_PORT_OFS2    72u
    /** @brief Offset hlavičky MZF v obrazu se zavaděčem (hlavička SRAM a FSIZE zavaděče). */
#define ROMDISK_LOADER_MZF_OFS      ( ROMDISK_SRAM_HEADER_SIZE + ROMDISK_LOADER_FSIZE )
    /** @brief Nejvýš bajtů UTF-8 ve jménu MZF (16 znaků Sharp MZ po 4 bajtech a nula). */
#define ROMDISK_MZF_NAME_MAX        ( 16 * 4 + 1 )


    /**
     * @brief Výsledek převodu MZF na obraz ROM disku (romdisk_image_from_mzf()).
     */
    typedef enum en_ROMDISK_MZF {
        ROMDISK_MZF_OK = 0,             /**< Převedeno. */
        ROMDISK_MZF_ERR_HEADER = 1,     /**< Soubor je kratší než hlavička MZF, nebo jméno nemá ukončení 0Dh. */
        ROMDISK_MZF_ERR_SHORT = 2,      /**< Data jsou kratší než FSIZE z hlavičky MZF. */
        ROMDISK_MZF_ERR_EMPTY = 3,      /**< MZF nemá žádná data (FSIZE 0). */
        ROMDISK_MZF_ERR_TOO_LONG = 4,   /**< Zarovnaná délka je nad ROMDISK_IPL_FSIZE_MAX (`@RDLOAD` by nenačetl vše). */
        ROMDISK_MZF_ERR_FSTRT = 5,      /**< FSTRT pod 1000h (kromě FSTRT = FEXEC = 0): data by šla do dolní ROM. */
        ROMDISK_MZF_ERR_END = 6,        /**< FSTRT + zarovnaná délka (se zavaděčem délka těla) je nad 0D000h (VRAM, porty, ROM). */
        ROMDISK_MZF_ERR_LOADER_PLACE = 7 /**< Se zavaděčem: tělo zasahuje do obou míst zavaděče (1200h až 12A4h i 0CF5Bh až 0CFFFh). */
    } en_ROMDISK_MZF;


    /**
     * @brief Údaje o MZF převedeném na obraz ROM disku.
     *
     * Invariant při `valid` = 1 a `loader` = 0: `fsize` = `size` + `padding`,
     * `fsize` mod 256 = 0A5h, `padding` < 256. Při `loader` = 1: `fsize` =
     * ROMDISK_LOADER_FSIZE (FSIZE zavaděče v hlavičce SRAM), `padding` = 0,
     * `loader_addr` je ROMDISK_LOADER_ADDR_LOW nebo ROMDISK_LOADER_ADDR_HIGH.
     */
    typedef struct st_ROMDISK_MZF_INFO {
        int valid;                          /**< 1 = obraz vznikl z MZF, ostatní pole platí. */
        uint8_t ftype;                      /**< Typ souboru z hlavičky MZF (01h = strojový kód). */
        char name[ROMDISK_MZF_NAME_MAX];    /**< Jméno z hlavičky MZF v UTF-8 (evropská znaková sada). */
        uint16_t size;                      /**< Délka dat podle hlavičky MZF. */
        uint16_t fstrt;                     /**< Zaváděcí adresa z hlavičky MZF. */
        uint16_t fexec;                     /**< Startovací adresa z hlavičky MZF. */
        uint16_t fsize;                     /**< FSIZE v hlavičce SRAM (délka i s výplní). */
        uint16_t padding;                   /**< Počet bajtů výplně 00h za daty (se zavaděčem 0). */
        int loader;                         /**< 1 = obraz s naším zavaděčem (romdisk_image_from_mzf_loader()). */
        uint16_t loader_addr;               /**< Kam `]GOPGM` zavaděč přesune a kde ho spustí (jen s `loader` = 1). */
        uint32_t ignored;                   /**< Bajtů souboru za daty prvního MZF, které se nepoužily. */
    } st_ROMDISK_MZF_INFO;


    /**
     * @brief Zavede IPL obraz po resetu sám? Důvod, proč ne (romdisk_image_diagnose()).
     *
     * Pořadí odpovídá pořadí kroků IPL (`IPLRD` 0E8F2h, ř. 1629 až 1636):
     * první nesplněný krok rozhoduje.
     */
    typedef enum en_ROMDISK_IPL {
        ROMDISK_IPL_BOOTS = 0,          /**< Zavede a spustí (bajt 0, oba součty a délka sedí). */
        ROMDISK_IPL_NO_IMAGE = 1,       /**< Žádný obraz (bez souboru, nebo soubor nejde použít): na portech je FFh. */
        ROMDISK_IPL_BASE_A8 = 2,        /**< Báze 0A8h: IPL zkouší jen 0F8h, program spustí příkaz monitoru EB. */
        ROMDISK_IPL_BYTE0 = 3,          /**< Bajt 0 není 0A5h: `@???RD` kazetu nenajde, IPL pokračuje Quick Diskem. */
        ROMDISK_IPL_HEADER_SUM = 4,     /**< Součet hlavičky nesedí: "SRAM:Check sum err" a menu IPL. */
        ROMDISK_IPL_TOO_LONG = 5,       /**< Horní bajt FSIZE nad 80h: `@RDLOAD` nenačte celá data (součet pak nesedí `[neověřeno]`, záleží na RAM). */
        ROMDISK_IPL_DATA_SUM = 6,       /**< Součet dat nesedí: "SRAM:Check sum err" a menu IPL. */
        ROMDISK_IPL_FDC_FIRST = 7       /**< IPL najde řadič FDC (`@???FD`) dřív než ROM disk a k ROM disku nedojde (romdisk_image_apply_fdc()). */
    } en_ROMDISK_IPL;


    /**
     * @brief Uvidí IPL po resetu řadič FDC? (romdisk_image_apply_fdc(), plán R3)
     *
     * IPL (0E813h) po testu kláves M, Q a C volá `@???FD` (0E8D5h, ř. 1603
     * až 1610 výpisu): zapíše 0A5h do registru stopy na portu 0D9h a čte ho
     * zpět. Když hodnota zůstala, pokračuje `IPLFD` (0E8CCh): `@FDBOOT`
     * zavede `IPLPRO` z diskety, nebo při chybě vypíše zprávu (např. "Make
     * ready FD", `FDERR0` 0E4BAh) a menu IPL (`FDCERR` 0E4C2h vrátí řízení
     * na 0E8D2h, `JP ]IPL`). K `IPLRD` (0E8F2h, ROM disk) se v obou
     * případech nedostane.
     */
    typedef enum en_ROMDISK_FDC {
        ROMDISK_FDC_NONE = 0,           /**< Řadič FDC0 (porty 0D8h až 0DFh) není připojený: `@???FD` ho nenajde. */
        ROMDISK_FDC_HIDDEN = 1,         /**< Řadič je připojený, ale karta Unicard (0.37, volba `fdc_hide_empty`) ho před `@???FD` skryje. */
        ROMDISK_FDC_SEEN = 2,           /**< IPL řadič najde a zkouší disketu. */
        ROMDISK_FDC_UNKNOWN = 3         /**< Karta ho skryje jen se souborem `/unicard/fd0disabled.cfg` na SD, který firmware ještě nečetl (mechanika A má obraz). */
    } en_ROMDISK_FDC;


    /**
     * @brief Rozbor obrazu z pohledu IPL (romdisk_image_diagnose()).
     *
     * Hodnoty hlavičky platí, i když IPL obraz nezavede (čtou se z bajtů
     * 0 až 8 tak, jak jsou; za koncem obrazu je FFh).
     *
     * Invariant: `ipl` = `image_ipl`, kromě `fdc` ROMDISK_FDC_SEEN nebo
     * ROMDISK_FDC_UNKNOWN, kdy `ipl` = ROMDISK_IPL_FDC_FIRST.
     */
    typedef struct st_ROMDISK_DIAG {
        en_ROMDISK_IPL ipl;     /**< Zavede IPL obraz, nebo proč ne (první nesplněný krok IPL včetně řadiče FDC). */
        en_ROMDISK_IPL image_ipl; /**< Totéž jen podle obrazu, bez řadiče FDC; nikdy ROMDISK_IPL_FDC_FIRST. */
        en_ROMDISK_FDC fdc;     /**< Uvidí IPL řadič FDC (romdisk_image_apply_fdc()); romdisk_image_diagnose() dá ROMDISK_FDC_NONE. */
        uint16_t fsize;         /**< FSIZE z hlavičky obrazu. */
        uint16_t fstrt;         /**< FSTRT z hlavičky obrazu. */
        uint16_t fexec;         /**< FEXEC z hlavičky obrazu. */
        uint16_t data_sum;      /**< Součet dat uložený v hlavičce. */
        uint16_t data_sum_calc; /**< Součet dat spočítaný z obrazu (16 bitů jako `@RDCRC`). */
        uint8_t head_sum;       /**< Součet hlavičky uložený v bajtu 8. */
        uint8_t head_sum_calc;  /**< Součet bajtů 0 až 7 spočítaný jako `JE729`. */
    } st_ROMDISK_DIAG;


    /**
     * @brief Součet jako `@RDCRC`: počet jedničkových bitů v bloku, 16 bitů (přetéká).
     * @param data Blok (NULL jen s @p len 0).
     * @param len Délka bloku.
     * @return Počet jedničkových bitů mod 65536.
     */
    extern uint16_t romdisk_image_bitsum16 ( const uint8_t *data, uint32_t len );

    /**
     * @brief Je soubor MZF? Podle přípony a hlavičky.
     *
     * Přípona `.mzf`, `.mzt` nebo `.m12` (bez ohledu na velikost písmen)
     * = MZF; platnost hlavičky pak ověří romdisk_image_from_mzf() a chybu
     * ohlásí. Jiná přípona = MZF jen tehdy, když bajt 0 není 0A5h (obraz
     * ROM disku s ním začíná), jméno v bajtech 1 až 11h má ukončení 0Dh
     * a soubor je přesně 128 bajtů hlavičky + FSIZE z hlavičky MZF dlouhý.
     * Jinak obraz bez převodu.
     * @param data Obsah souboru (nebo jeho začátek, aspoň 128 bajtů pro rozhodnutí podle obsahu).
     * @param len Počet bajtů v @p data.
     * @param file_len Celá délka souboru (UINT32_MAX = neznámá, delší než @p data).
     * @param path Cesta (pro příponu; smí být NULL).
     * @return 1 = MZF, 0 = obraz bez převodu.
     */
    extern int romdisk_image_is_mzf ( const uint8_t *data, uint32_t len, uint32_t file_len, const char *path );

    /**
     * @brief Převede MZF na obraz ROM disku, který IPL po resetu zavede z báze 0F8h.
     *
     * Obraz = hlavička SRAM (FSIZE, FSTRT a FEXEC z MZF, součet dat, součet
     * hlavičky) + data MZF + výplň 00h, aby FSIZE mod 256 = 0A5h (bajt 0
     * obrazu, `@???RD`). Výplň je za programem a započítá se do FSIZE
     * i do součtu dat (bajty 00h součet nemění); `]GOPGM` ji zkopíruje za
     * program (FSTRT + délka MZF až FSTRT + FSIZE - 1). Odmítne MZF, které
     * IPL nemůže zavést celé nebo by ho zkopíroval mimo RAM: viz
     * en_ROMDISK_MZF a popis souboru. Typ MZF se nekontroluje (IPL spustí
     * každý soubor jako strojový kód; varování dává volající podle `ftype`).
     * @param mzf Obsah souboru MZF (hlavička 128 bajtů a data).
     * @param len Délka @p mzf.
     * @param image Výstup: obraz (aspoň ROMDISK_SRAM_HEADER_SIZE + ROMDISK_IPL_FSIZE_MAX bajtů).
     * @param image_size Výstup: délka obrazu (9 + FSIZE); při chybě 0.
     * @param info Výstup: údaje o MZF (smí být NULL); při chybě `valid` = 0, ostatní pole podle toho, kam se došlo.
     * @return ROMDISK_MZF_OK, nebo důvod odmítnutí (obraz se pak nemění).
     */
    extern en_ROMDISK_MZF romdisk_image_from_mzf ( const uint8_t *mzf, uint32_t len, uint8_t *image, uint32_t *image_size,
                                                   st_ROMDISK_MZF_INFO *info );

    /**
     * @brief Převede MZF na obraz ROM disku s naším zavaděčem (plán R4).
     *
     * Obraz = hlavička SRAM zavaděče (FSIZE 0A5h, FSTRT = FEXEC = místo
     * zavaděče, součty) + kód zavaděče s výplní 00h + celá hlavička MZF
     * (128 B, beze změny) + tělo MZF (`size` bajtů, bez výplně). Zavaděč
     * leží na 1200h, a když tělo zasahuje do 1200h až 12A4h, na 0CF5Bh.
     * Meze těla: FSTRT od 1000h (nebo FSTRT = FEXEC = 0, zavaděč pak sám
     * namapuje dolní RAM jako `]GOPGM`), FSTRT + `size` nejvýš 0D000h, tělo
     * mimo místo zavaděče. Mez `@RDLOAD` 80A5h se těla netýká. Typ MZF se
     * nekontroluje (jako romdisk_image_from_mzf()).
     * @param mzf Obsah souboru MZF (hlavička 128 bajtů a data).
     * @param len Délka @p mzf.
     * @param base Báze portů ROM disku (0F8h nebo 0A8h): zavaděč čte z báze + 1.
     * @param image Výstup: obraz (ROMDISK_LOADER_MZF_OFS + 128 + 0D000h bajtů stačí, tedy i 64 KB).
     * @param image_size Výstup: délka obrazu (ROMDISK_LOADER_MZF_OFS + 128 + `size`); při chybě 0.
     * @param info Výstup (smí být NULL); při úspěchu `loader` = 1 a `loader_addr`.
     * @return ROMDISK_MZF_OK, nebo důvod odmítnutí (nikdy ROMDISK_MZF_ERR_TOO_LONG); obraz se při chybě nemění.
     */
    extern en_ROMDISK_MZF romdisk_image_from_mzf_loader ( const uint8_t *mzf, uint32_t len, unsigned base, uint8_t *image,
                                                          uint32_t *image_size, st_ROMDISK_MZF_INFO *info );

    /**
     * @brief Anglický text důvodu odmítnutí MZF pro hlášení (bez lokalizace, jádro emulátoru).
     * @param r Výsledek romdisk_image_from_mzf().
     * @return Statický řetězec.
     */
    extern const char *romdisk_image_mzf_error_string ( en_ROMDISK_MZF r );

    /**
     * @brief Rozbor obrazu: zavede ho IPL po resetu, a když ne, proč (en_ROMDISK_IPL).
     * @param image Obraz (ROMDISK_IMAGE_MAX bajtů, za @p image_size FFh, jak ho drží g_romdisk).
     * @param image_size Počet bajtů obrazu ze souboru (0 = bez obrazu).
     * @param image_max Délka bufferu @p image (data se sčítají jen v něm).
     * @param base Báze portů (0F8h nebo 0A8h).
     * @param d Výstup.
     * @post `fdc` = ROMDISK_FDC_NONE a `ipl` = `image_ipl`: rozbor jen podle
     *       obrazu; řadič FDC doplní romdisk_image_apply_fdc().
     */
    extern void romdisk_image_diagnose ( const uint8_t *image, uint32_t image_size, uint32_t image_max, unsigned base,
                                         st_ROMDISK_DIAG *d );

    /**
     * @brief Doplní do rozboru, zda IPL dřív najde řadič FDC (pořadí IPL: `@???FD` před `IPLRD`, plán R3).
     *
     * Řadič, který IPL uvidí (ROMDISK_FDC_SEEN), i řadič, který karta skryje
     * jen podle souboru na SD, který ještě nečetla (ROMDISK_FDC_UNKNOWN),
     * dá ROMDISK_IPL_FDC_FIRST: s disketou v mechanice A IPL zkusí zavést
     * ji, bez ní vypíše "Make ready FD" a menu; ROM disk nezkusí.
     * @param d Rozbor z romdisk_image_diagnose() (mění se).
     * @param fdc Co uvidí `@???FD`.
     * @post `fdc` nastavené, `image_ipl` beze změny, `ipl` podle invariantu st_ROMDISK_DIAG.
     */
    extern void romdisk_image_apply_fdc ( st_ROMDISK_DIAG *d, en_ROMDISK_FDC fdc );

    /**
     * @brief Klíčové slovo stavu řadiče pro MCP (`none`, `hidden`, `seen`, `unknown`).
     * @param fdc Stav.
     * @return Statický řetězec; "" pro neplatnou hodnotu.
     */
    extern const char *romdisk_image_fdc_name ( en_ROMDISK_FDC fdc );

    /**
     * @brief Klíčové slovo důvodu pro MCP (`boots`, `no_image`, `base_a8`, `byte0`, `header_sum`, `too_long`, `data_sum`, `fdc_first`).
     * @param ipl Důvod.
     * @return Statický řetězec; "" pro neplatnou hodnotu.
     */
    extern const char *romdisk_image_ipl_name ( en_ROMDISK_IPL ipl );


#ifdef __cplusplus
}
#endif

#endif /* ROMDISK_IMAGE_H */
