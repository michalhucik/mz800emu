/*
 * File:   unicard_ff.h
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
 * @file unicard_ff.h
 * @brief Model souborového systému FatFs R0.13a nad adresářem hostitele.
 *
 * Společná vrstva pro moduly firmwaru karty Unicard, které na kartě
 * používají FatFs R0.13a (konfigurace `FF_USE_LFN 1`, `FF_LFN_UNICODE 0`,
 * `FF_FS_RPATH 2`, `FF_VOLUMES 1`, `FF_FS_LOCK 0`). Kořen SD karty je
 * adresář hostitele; vrstva z něj dělá svazek FAT tak, jak by ho viděla
 * FatFs: jména v kódové stránce OEM, dlouhá jména (LFN) a jména 8.3 podle
 * pravidel `create_name()`, `gen_numname()` a `get_fileinfo()`, kódy
 * FRESULT, pracovní adresář, chování `f_lseek()` za koncem souboru,
 * velikost v adresářové položce až po `f_sync()`.
 *
 * Vrstva nezná žádnou verzi firmwaru: parametry varianty FatFs
 * (st_UNICARD_FF_PARAMS) jsou vstup od modulu. Funkce se jmenují jako
 * v FatFs (předpona `unicard_ff_`), aby šel kód firmwaru přenést
 * řádek po řádku.
 *
 * Co se od FatFs na kartě vědomě liší, protože to adresář hostitele
 * neumí (seznam v devdoc/unicard/firmware-moduly.md):
 * - pořadí položek adresáře je stálé pravidlo (adresáře první, pak podle
 *   jména bez ohledu na velikost písmen), ne pořadí vytvoření na FAT,
 * - aliasy 8.3 (`~N`) se počítají při každém čtení adresáře v tomto
 *   pořadí; na FAT se přidělí jednou při vytvoření a nemění se,
 * - položky, které by na FAT nemohly existovat (neplatné znaky, dvě jména
 *   lišící se jen velikostí písmen na hostiteli, který je rozlišuje), se
 *   vynechají,
 * - obsah souboru prodlouženého `f_lseek()` za konec jsou nuly (na FAT
 *   zbytky starých clusterů),
 * - smazání, přejmenování otevřeného souboru a přesun adresáře do vlastního
 *   podstromu odmítne hostitel (FR_DENIED); FatFs bez zámků by je provedla,
 * - velikost svazku a volné místo jsou údaje disku hostitele v sektorech
 *   po 512 B.
 *
 * Zápisové operace respektují režim SD jen pro čtení (unicard_test_readonly():
 * FatFs vrací FR_WRITE_PROTECTED jako u chráněného média) a ukončují osu
 * historie (replay_hist_note_cut("unicard_sd")), stejně jako unicard_hostfs.
 *
 * Vlákna: všechny funkce volá jen emulátorové vlákno.
 *
 * Část kódu (tabulka CP852, převod na velká písmena, tvorba jména 8.3) je
 * přepsaná z FatFs R0.13a, Copyright (C) 2017, ChaN; licenční podmínka FatFs
 * je v unicard_ff.c.
 */

#ifndef UNICARD_FF_H
#define UNICARD_FF_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdio.h>

#include <glib.h>

#include "unicard_state.h"

#include "ff_result.h"
#include "ff_open_mode.h"


/** @brief FatFs FA_OPEN_APPEND (FA_SEEKEND | FA_OPEN_ALWAYS); firmware 0.37 ho maskuje na FA_OPEN_ALWAYS. */
#define UNICARD_FF_FA_OPEN_APPEND   0x30

/** @brief Atribut: jen pro čtení (AM_RDO). */
#define UNICARD_FF_AM_RDO   0x01
/** @brief Atribut: skrytý (AM_HID). */
#define UNICARD_FF_AM_HID   0x02
/** @brief Atribut: systémový (AM_SYS). */
#define UNICARD_FF_AM_SYS   0x04
/** @brief Atribut: adresář (AM_DIR). */
#define UNICARD_FF_AM_DIR   0x10
/** @brief Atribut: archiv (AM_ARC). */
#define UNICARD_FF_AM_ARC   0x20

/** @brief Velikost pole `altname` (FF_SFN_BUF + 1). */
#define UNICARD_FF_SFN_BUF  13
/** @brief Velikost pole `fname` (FF_LFN_BUF + 1). */
#define UNICARD_FF_LFN_BUF  256


    /**
     * @brief Parametry varianty FatFs, se kterou firmware na kartě běží.
     *
     * Invariant: `max_lfn` 12 až 255; `code_page` je 852 (jiná kódová
     * stránka zatím není, unicard_ff_mount() ji odmítne).
     */
    typedef struct st_UNICARD_FF_PARAMS {
        unsigned max_lfn;       /**< FF_MAX_LFN: délka bufferu LFN ve znacích UTF-16 (dlouhé jméno má nejvýš max_lfn - 1 znaků). */
        unsigned code_page;     /**< FF_CODE_PAGE: kódová stránka OEM jmen (852). */
    } st_UNICARD_FF_PARAMS;


    /**
     * @brief Zdroj času pro adresářové položky (GET_FATTIME() firmwaru).
     * @param[out] fdate Datum FAT ((rok - 1980) << 9 | měsíc << 5 | den).
     * @param[out] ftime Čas FAT (hodina << 11 | minuta << 5 | sekunda / 2).
     */
    typedef void ( *unicard_ff_fattime_cb ) ( uint16_t *fdate, uint16_t *ftime );


    struct st_UNICARD_FF_FIL;

    /**
     * @brief Svazek: kořen SD na hostiteli a stav FatFs (pracovní adresář).
     *
     * Vlastnictví: `root` a `cdir` patří svazku (unicard_ff_mount() je
     * alokuje, unicard_ff_unmount() uvolní). Seznam `open_files` jsou
     * otevřené soubory svazku (nevlastní je, jen na ně ukazuje).
     * Invariant po mount: `root` je absolutní cesta bez koncového oddělovače,
     * `cdir` je cesta pracovního adresáře relativní ke kořeni v podobě
     * jmen hostitele oddělených '/', "" = kořen.
     */
    typedef struct st_UNICARD_FF {
        char *root;                         /**< Kořen SD na hostiteli (UTF-8), NULL = nepřipojeno. */
        char *cdir;                         /**< Pracovní adresář (FatFs fs->cdir) relativně ke kořeni. */
        st_UNICARD_FF_PARAMS par;           /**< Varianta FatFs. */
        unicard_ff_fattime_cb fattime;      /**< Čas pro zápis adresářových položek (NULL = čas hostitele). */
        struct st_UNICARD_FF_FIL *open_files; /**< Otevřené soubory (kvůli velikosti v adresářové položce). */
    } st_UNICARD_FF;


    /**
     * @brief Otevřený soubor (FatFs FIL).
     *
     * `fs` != NULL znamená otevřený soubor (FatFs `fp->obj.fs`). Ostatní
     * položky mají význam jen u otevřeného souboru. Vlastnictví: `host_path`
     * a `fh` patří objektu, uvolní je unicard_ff_close() nebo
     * unicard_ff_fil_forget().
     * Invariant: `fptr` <= `objsize` (f_read čte jen do konce, f_lseek bez
     * FA_WRITE ofset ořízne, se zápisem soubor prodlouží; obnova ze snapshotu
     * jiný stav odmítne). unicard_ff_write() přesto počítá délku zápisu tak,
     * aby nepřesáhla vstup ani při porušeném invariantu.
     */
    typedef struct st_UNICARD_FF_FIL {
        st_UNICARD_FF *fs;          /**< Svazek, NULL = soubor zavřený. */
        FILE *fh;                   /**< Soubor hostitele. */
        char *host_path;            /**< Úplná cesta na hostiteli (UTF-8). */
        uint8_t flag;               /**< Režim FA_READ, FA_WRITE a interní příznak změny. */
        uint32_t fptr;              /**< Ukazatel souboru (fp->fptr). */
        uint32_t objsize;           /**< Velikost souboru podle FatFs (fp->obj.objsize). */
        uint32_t dir_size;          /**< Velikost zapsaná v adresářové položce (do příštího f_sync). */
        uint16_t dir_fdate;         /**< Datum v adresářové položce. */
        uint16_t dir_ftime;         /**< Čas v adresářové položce. */
        uint8_t dir_valid;          /**< 1 = dir_* platí místo údajů hostitele (soubor je otevřený). */
        struct st_UNICARD_FF_FIL *next_open; /**< Další otevřený soubor svazku. */
    } st_UNICARD_FF_FIL;


    /**
     * @brief Informace o položce adresáře (FatFs FILINFO, OEM jména).
     *
     * Prvních pět položek odpovídá 22 bajtům struktury FatFs na kartě
     * (unicard_ff_filinfo_pack22()). `fname[0] == 0` znamená konec adresáře.
     */
    typedef struct st_UNICARD_FF_FILINFO {
        uint32_t fsize;                         /**< Velikost souboru. */
        uint16_t fdate;                         /**< Datum poslední změny (FAT). */
        uint16_t ftime;                         /**< Čas poslední změny (FAT). */
        uint8_t fattrib;                        /**< Atributy AM_*. */
        char altname[UNICARD_FF_SFN_BUF];       /**< Jméno 8.3 (OEM), "" podle pravidla get_fileinfo(). */
        char fname[UNICARD_FF_LFN_BUF];         /**< Hlavní jméno (OEM): LFN, nebo 8.3 s velikostí písmen. */
    } st_UNICARD_FF_FILINFO;


    struct st_UNICARD_FF_ENT;

    /**
     * @brief Otevřený adresář (FatFs DIR).
     *
     * `fs` != NULL znamená otevřený adresář (FatFs `dp->obj.fs`). Položky
     * se načtou při otevření (pořadí a aliasy 8.3 podle stálého pravidla);
     * velikost, čas a atributy se čtou při každém unicard_ff_readdir(),
     * položka, která mezitím na hostiteli zmizela, se přeskočí.
     * Vlastnictví: `host_dir` a `ents` patří objektu (unicard_ff_closedir()).
     */
    typedef struct st_UNICARD_FF_DIR {
        st_UNICARD_FF *fs;                  /**< Svazek, NULL = zavřený. */
        char *host_dir;                     /**< Úplná cesta adresáře na hostiteli. */
        struct st_UNICARD_FF_ENT *ents;     /**< Položky (interní). */
        unsigned count;                     /**< Počet položek. */
        unsigned index;                     /**< Další čtená položka. */
    } st_UNICARD_FF_DIR;


    /**
     * @brief Připojí svazek nad adresářem hostitele (FatFs f_mount).
     *
     * Pracovní adresář je kořen. Adresář `host_root` musí existovat.
     * @param vol Svazek (přepíše se; dřív připojený svazek nejdřív odpojit).
     * @param host_root Kořen SD na hostiteli (UTF-8).
     * @param par Varianta FatFs.
     * @param fattime Zdroj času adresářových položek (NULL = čas hostitele).
     * @return FR_OK; FR_INVALID_PARAMETER při neznámé kódové stránce nebo
     *         neplatném `max_lfn`; FR_NOT_READY, když kořen není adresář.
     * @post Při FR_OK vlastní svazek kopii `host_root`.
     */
    extern FRESULT unicard_ff_mount ( st_UNICARD_FF *vol, const char *host_root, const st_UNICARD_FF_PARAMS *par, unicard_ff_fattime_cb fattime );

    /**
     * @brief Odpojí svazek: uvolní kořen a pracovní adresář.
     *
     * Otevřené soubory a adresáře musí volající zavřít dřív (unicard_ff_close(),
     * unicard_ff_closedir()); seznam otevřených souborů se jen odpojí.
     * @param vol Svazek (NULL nebo nepřipojený = nic).
     */
    extern void unicard_ff_unmount ( st_UNICARD_FF *vol );

    /**
     * @brief Otevře nebo vytvoří soubor (FatFs f_open).
     *
     * Režim se maskuje jako ve FatFs (FA_READ, FA_WRITE, FA_CREATE_NEW,
     * FA_CREATE_ALWAYS, FA_OPEN_ALWAYS; FA_OPEN_APPEND posune ukazatel na konec).
     * Chyby: FR_INVALID_DRIVE (dvojtečka v cestě jinde než "0:"),
     * FR_WRITE_PROTECTED (zápisový režim a SD jen pro čtení), FR_INVALID_NAME,
     * FR_NO_PATH, FR_NO_FILE (neexistuje, nebo je to adresář), FR_DENIED
     * (jen pro čtení, přepsání adresáře, nebo 99 kolizí aliasu), FR_EXIST
     * (FA_CREATE_NEW), FR_DISK_ERR (hostitel soubor neotevřel).
     * @param vol Svazek.
     * @param fp Objekt souboru; když je otevřený, nejdřív se zahodí bez zápisu
     *        (unicard_ff_fil_forget(), FatFs objekt přepíše).
     * @param path Cesta v kódové stránce OEM, ukončená bajtem < 20h.
     * @param mode Režim FA_*.
     * @return FRESULT; při chybě je `fp->fs` NULL.
     * @post Při FR_OK je `fp->fptr` 0 (FA_OPEN_APPEND: velikost), soubor
     *       vytvořený nebo zkrácený má příznak změny a v adresářové položce
     *       velikost 0.
     */
    extern FRESULT unicard_ff_open ( st_UNICARD_FF *vol, st_UNICARD_FF_FIL *fp, const char *path, uint8_t mode );

    /**
     * @brief Otevře obraz jednotky karty jako firmware (`f_open` s FA_READ | FA_WRITE).
     *
     * Firmware otevírá obrazy svých jednotek (Quick Disk, mechaniky FDD,
     * RAM disk, EMM, SASI) pro čtení i zápis; skutečná karta ochranu SD
     * nečte (`diskio.c` `disk_status` STA_PROTECT nevrací). Bez Read-only SD
     * je to unicard_ff_open() s FA_READ | FA_WRITE. S Read-only SD (volba
     * emulátoru, unicard_test_readonly()) platí tytéž podmínky (soubor musí
     * existovat, adresář = FR_NO_FILE, atribut jen pro čtení = FR_DENIED),
     * ochrana SD se nekontroluje a soubor se otevře jen pro čtení (`flag`
     * FA_READ): jednotka obraz dostane, ale na SD nic nezapíše (o to se
     * stará zařízení emulátoru, které obraz drží v paměti).
     * @param vol Svazek.
     * @param fp Objekt souboru (jako unicard_ff_open()).
     * @param path Cesta na kartě.
     * @return FRESULT jako unicard_ff_open() s FA_READ | FA_WRITE, s Read-only
     *         SD nikdy FR_WRITE_PROTECTED.
     * @note Nevolá se znovu zevnitř (příznak režimu je statický).
     */
    extern FRESULT unicard_ff_open_unit ( st_UNICARD_FF *vol, st_UNICARD_FF_FIL *fp, const char *path );

    /**
     * @brief Zapíše změny souboru (FatFs f_sync).
     *
     * U změněného souboru upraví velikost souboru na hostiteli na `objsize`,
     * nastaví čas změny ze zdroje času svazku a velikost v adresářové položce.
     * Chyba vyprázdnění bufferu stdio nebo změny délky = FR_DISK_ERR; příznak
     * změny (FA_MODIFIED) pak zůstane a unicard_ff_close() soubor nezavře.
     * @param fp Otevřený soubor.
     * @return FR_OK; FR_INVALID_OBJECT u zavřeného; FR_DISK_ERR při chybě hostitele.
     */
    extern FRESULT unicard_ff_sync ( st_UNICARD_FF_FIL *fp );

    /**
     * @brief Funkce vyprázdnění bufferu stdio (signatura fflush).
     * @param fh Soubor.
     * @return 0 = OK, jinak chyba (jako fflush).
     */
    typedef int (*unicard_ff_flush_fn_t) ( FILE *fh );

    /**
     * @brief Nahradí vyprázdnění bufferu u f_sync a změny délky (jen testy: řízená chyba zápisu).
     * @param fn Funkce, NULL = fflush.
     * @pre Emu vlákno.
     */
    extern void unicard_ff_set_flush_fn ( unicard_ff_flush_fn_t fn );

    /**
     * @brief Funkce zápisu dat do souboru hostitele (signatura fwrite).
     * @param ptr Data.
     * @param size Velikost prvku.
     * @param n Počet prvků.
     * @param fh Soubor.
     * @return Počet zapsaných prvků; méně než @p n = chyba zápisu (jako fwrite).
     */
    typedef size_t (*unicard_ff_fwrite_fn_t) ( const void *ptr, size_t size, size_t n, FILE *fh );

    /**
     * @brief Nahradí zápis dat v unicard_ff_write() (jen testy: řízená chyba zápisu).
     * @param fn Funkce, NULL = fwrite.
     * @pre Emu vlákno.
     */
    extern void unicard_ff_set_fwrite_fn ( unicard_ff_fwrite_fn_t fn );

    /**
     * @brief Funkce přidělení místa prodloužené části souboru hostitele.
     * @param fh Soubor (délka už je @p from + @p len).
     * @param from Začátek prodloužené části.
     * @param len Délka prodloužené části.
     * @return 0 = OK, jinak chyba (jako posix_fallocate).
     */
    typedef int (*unicard_ff_alloc_fn_t) ( FILE *fh, uint32_t from, uint32_t len );

    /**
     * @brief Nahradí přidělení místa při prodloužení f_lseek (jen testy: řízená chyba).
     *
     * Výchozí funkce volá na Linuxu posix_fallocate, jinde nic nedělá.
     * @param fn Funkce, NULL = výchozí.
     * @pre Emu vlákno.
     */
    extern void unicard_ff_set_alloc_fn ( unicard_ff_alloc_fn_t fn );

    /**
     * @brief Zavře soubor (FatFs f_close = f_sync a zneplatnění).
     *
     * Jako ve FatFs: když f_sync selže, soubor zůstane otevřený a chyba se vrátí.
     * @param fp Soubor.
     * @return FRESULT z f_sync; FR_INVALID_OBJECT u zavřeného.
     */
    extern FRESULT unicard_ff_close ( st_UNICARD_FF_FIL *fp );

    /**
     * @brief Zahodí objekt souboru bez zápisu změn (firmware `memset(&fh, 0, ...)`).
     *
     * Zavře soubor hostitele (data už zapsaná funkcí unicard_ff_write() na
     * hostiteli zůstanou), velikost na hostiteli ani adresářovou položku
     * neupravuje. Po volání je objekt ve stavu "zavřený".
     * @param fp Soubor (otevřený i zavřený).
     */
    extern void unicard_ff_fil_forget ( st_UNICARD_FF_FIL *fp );

    /**
     * @brief Opustí otevřený soubor bez f_close (firmware přepíše objekt FIL novým f_open).
     *
     * FatFs zapisuje data do clusterů hned, adresářovou položku (velikost,
     * čas) ale až f_sync. Objekt přepsaný bez zavření tedy nechá v adresáři
     * stav posledního f_sync nebo otevření: soubor na hostiteli se zkrátí na
     * `dir_size` (data za ní, zapsaná po posledním f_sync, se ztratí) a dostane
     * čas `dir_fdate` / `dir_ftime` (kromě nové položky s datem 0). Data uvnitř
     * `dir_size` zůstanou přepsaná. Bez změny od posledního f_sync jen zavře.
     * Změna souboru ukončí osu historie (`unicard_sd`).
     * @param fp Soubor (otevřený i zavřený).
     * @post Objekt je ve stavu "zavřený" (jako unicard_ff_fil_forget()).
     */
    extern void unicard_ff_fil_abandon ( st_UNICARD_FF_FIL *fp );

    /**
     * @brief Čte ze souboru (FatFs f_read).
     * @param fp Soubor.
     * @param buff Cíl.
     * @param btr Počet bajtů ke čtení.
     * @param[out] br Přečteno (nejvýš do `objsize`).
     * @return FR_OK; FR_DENIED bez FA_READ; FR_INVALID_OBJECT u zavřeného.
     */
    extern FRESULT unicard_ff_read ( st_UNICARD_FF_FIL *fp, void *buff, uint32_t btr, uint32_t *br );

    /**
     * @brief Zapisuje do souboru (FatFs f_write).
     *
     * Plný disk hostitele nebo zvětšení souboru, které by načalo rezervu
     * volného místa (`[UNICARD] sd_min_free_mb`, unicard_sd_reserve_allow()):
     * FR_OK a `*bw` menší než `btw` (jako FatFs na plné kartě). Rezerva se
     * měří při každém zápisu. Chyba hostitele (nastavení pozice, zápis) je
     * FR_DISK_ERR a `*bw` je skutečně zapsaný počet bajtů (ukazatel
     * a velikost se posunou jen o něj, příznak změny jen když něco zapsal).
     * Délka zápisu nikdy nepřesáhne `btw`.
     * @param fp Soubor.
     * @param buff Data.
     * @param btw Počet bajtů.
     * @param[out] bw Zapsáno.
     * @return FR_OK; FR_DENIED bez FA_WRITE; FR_INVALID_OBJECT u zavřeného;
     *         FR_DISK_ERR, když se zapnutou rezervou selže měření volného místa
     *         nebo selže nastavení pozice či zápis na hostiteli.
     */
    extern FRESULT unicard_ff_write ( st_UNICARD_FF_FIL *fp, const void *buff, uint32_t btw, uint32_t *bw );

    /**
     * @brief Přesune ukazatel souboru (FatFs f_lseek).
     *
     * Bez FA_WRITE se ofset za koncem ořízne na velikost; s FA_WRITE se soubor
     * prodlouží (objsize = ofset, příznak změny), nejvýš o místo nad rezervou
     * volného místa (unicard_sd_reserve_allow()); jinak se ukazatel zastaví
     * na konci povoleného místa (FatFs na plném disku obdobně, volající
     * ověří f_tell). Soubor hostitele se prodlouží hned a místo obsadí
     * (Windows nuly, Linux posix_fallocate; jinde jen ftruncate, které může
     * nechat řídký soubor), takže prodloužení nemůže započítat totéž místo
     * jako jiný otevřený soubor.
     * @param fp Soubor.
     * @param ofs Nová pozice.
     * @return FR_OK; FR_INVALID_OBJECT u zavřeného; FR_DISK_ERR, když se
     *         zapnutou rezervou selže měření volného místa nebo prodloužení
     *         souboru hostitele (ukazatel ani velikost se pak nezmění).
     */
    extern FRESULT unicard_ff_lseek ( st_UNICARD_FF_FIL *fp, uint32_t ofs );

    /**
     * @brief Zkrátí soubor na ukazateli (FatFs f_truncate).
     * @param fp Soubor.
     * @return FR_OK (i když je ukazatel na konci nebo za ním: nic se nestane);
     *         FR_DENIED bez FA_WRITE; FR_INVALID_OBJECT u zavřeného.
     */
    extern FRESULT unicard_ff_truncate ( st_UNICARD_FF_FIL *fp );

    /** @brief Ukazatel souboru (FatFs f_tell). @param fp Soubor. @return fptr. */
    extern uint32_t unicard_ff_tell ( const st_UNICARD_FF_FIL *fp );
    /** @brief Velikost souboru (FatFs f_size). @param fp Soubor. @return objsize. */
    extern uint32_t unicard_ff_size ( const st_UNICARD_FF_FIL *fp );
    /** @brief Konec souboru (FatFs f_eof). @param fp Soubor. @return 1, když fptr == objsize. */
    extern int unicard_ff_eof ( const st_UNICARD_FF_FIL *fp );

    /**
     * @brief Otevře adresář (FatFs f_opendir).
     * @param vol Svazek.
     * @param dp Objekt adresáře; otevřený se nejdřív zavře.
     * @param path Cesta (OEM); "" = pracovní adresář.
     * @return FR_OK; FR_NO_PATH (neexistuje nebo není adresář); FR_INVALID_NAME;
     *         FR_INVALID_DRIVE; FR_DISK_ERR (hostitel adresář nepřečetl).
     */
    extern FRESULT unicard_ff_opendir ( st_UNICARD_FF *vol, st_UNICARD_FF_DIR *dp, const char *path );

    /**
     * @brief Další položka adresáře (FatFs f_readdir).
     *
     * Položky "." a ".." se jako ve FatFs R0.13a (dir_read) nevracejí.
     * @param dp Adresář.
     * @param[out] fno Položka; na konci adresáře `fno->fname[0] == 0`.
     * @return FR_OK; FR_INVALID_OBJECT u zavřeného.
     */
    extern FRESULT unicard_ff_readdir ( st_UNICARD_FF_DIR *dp, st_UNICARD_FF_FILINFO *fno );

    /**
     * @brief Zavře adresář (uvolní načtené položky).
     * @param dp Adresář (zavřený = nic).
     */
    extern void unicard_ff_closedir ( st_UNICARD_FF_DIR *dp );

    /**
     * @brief Informace o souboru nebo adresáři (FatFs f_stat).
     * @param vol Svazek.
     * @param path Cesta (OEM).
     * @param[out] fno Informace.
     * @return FR_OK; FR_NO_FILE, FR_NO_PATH; FR_INVALID_NAME (kořen, "", ".."
     *         v kořeni); FR_INVALID_DRIVE.
     */
    extern FRESULT unicard_ff_stat ( st_UNICARD_FF *vol, const char *path, st_UNICARD_FF_FILINFO *fno );

    /**
     * @brief Smaže soubor nebo prázdný adresář (FatFs f_unlink).
     * @param vol Svazek.
     * @param path Cesta (OEM).
     * @return FR_OK; FR_NO_FILE, FR_NO_PATH, FR_INVALID_NAME (tečková položka,
     *         kořen); FR_DENIED (jen pro čtení, neprázdný nebo pracovní adresář,
     *         hostitel odmítl); FR_WRITE_PROTECTED.
     */
    extern FRESULT unicard_ff_unlink ( st_UNICARD_FF *vol, const char *path );

    /**
     * @brief Přejmenuje nebo přesune soubor či adresář (FatFs f_rename).
     * @param vol Svazek.
     * @param path_old Stará cesta (OEM).
     * @param path_new Nová cesta (OEM); jméno, které je jen jinou velikostí
     *        písmen téhož objektu, je povolené.
     * @return FR_OK; FR_NO_FILE, FR_NO_PATH, FR_INVALID_NAME, FR_EXIST,
     *         FR_DENIED; FR_WRITE_PROTECTED.
     */
    extern FRESULT unicard_ff_rename ( st_UNICARD_FF *vol, const char *path_old, const char *path_new );

    /**
     * @brief Vytvoří adresář (FatFs f_mkdir).
     * @param vol Svazek.
     * @param path Cesta (OEM).
     * @return FR_OK; FR_EXIST; FR_NO_PATH; FR_INVALID_NAME; FR_DENIED;
     *         FR_WRITE_PROTECTED.
     */
    extern FRESULT unicard_ff_mkdir ( st_UNICARD_FF *vol, const char *path );

    /**
     * @brief Změní pracovní adresář (FatFs f_chdir).
     * @param vol Svazek.
     * @param path Cesta (OEM).
     * @return FR_OK; FR_NO_PATH (neexistuje nebo není adresář); FR_INVALID_NAME.
     */
    extern FRESULT unicard_ff_chdir ( st_UNICARD_FF *vol, const char *path );

    /**
     * @brief Cesta pracovního adresáře (FatFs f_getcwd, FF_VOLUMES 1 = bez "0:").
     *
     * Kořen je "/", podadresář "/A/B"; jména jsou `fname` z get_fileinfo().
     * @param vol Svazek.
     * @param buff Výstup (OEM, ukončený nulou).
     * @param len Velikost bufferu.
     * @return FR_OK; FR_NOT_ENOUGH_CORE, když se cesta nevejde (pravidlo FatFs
     *         `i < n + 3`), `buff` je pak "".
     */
    extern FRESULT unicard_ff_getcwd ( st_UNICARD_FF *vol, char *buff, unsigned len );

    /**
     * @brief Nastaví čas změny (FatFs f_utime).
     * @param vol Svazek.
     * @param path Cesta (OEM).
     * @param fdate Datum FAT.
     * @param ftime Čas FAT.
     * @return FR_OK; FR_NO_FILE, FR_NO_PATH, FR_INVALID_NAME; FR_WRITE_PROTECTED;
     *         FR_DISK_ERR (hostitel čas nenastavil).
     */
    extern FRESULT unicard_ff_utime ( st_UNICARD_FF *vol, const char *path, uint16_t fdate, uint16_t ftime );

    /**
     * @brief Změní atributy (FatFs f_chmod).
     *
     * Maska se omezí na AM_RDO, AM_HID, AM_SYS, AM_ARC. Hostitel bez atributů
     * FAT (mimo Windows) uloží jen AM_RDO.
     * @param vol Svazek.
     * @param path Cesta (OEM).
     * @param attr Nové atributy.
     * @param mask Které atributy měnit.
     * @return FR_OK; FR_NO_FILE, FR_NO_PATH, FR_INVALID_NAME; FR_WRITE_PROTECTED.
     */
    extern FRESULT unicard_ff_chmod ( st_UNICARD_FF *vol, const char *path, uint8_t attr, uint8_t mask );

    /**
     * @brief Velikost a volné místo svazku v sektorech po 512 B.
     *
     * Odpovídá výpočtu firmwaru `(n_fatent - 2) * csize` a `fre_clust * csize`
     * z FatFs f_getfree; hodnoty jsou disku hostitele (ořezané na 32 bitů),
     * volné = místo dostupné tomuto procesu (Windows lpFreeBytesAvailableToCaller,
     * tedy i s kvótami) minus rezerva `[UNICARD] sd_min_free_mb`
     * (unicard_sd_free_sectors()).
     * @param vol Svazek.
     * @param[out] tot_sect Celkem sektorů.
     * @param[out] fre_sect Volných sektorů.
     * @return FR_OK; FR_DISK_ERR, když hostitel údaje nedá.
     */
    extern FRESULT unicard_ff_getfree ( st_UNICARD_FF *vol, uint32_t *tot_sect, uint32_t *fre_sect );

    /**
     * @brief Najde cestu na hostiteli k existujícímu souboru (pro zařízení emulátoru).
     *
     * Cesta se vyhodnotí stejně jako ve f_open (pracovní adresář, aliasy 8.3,
     * velikost písmen).
     * @param vol Svazek.
     * @param path Cesta (OEM).
     * @param[out] host_path Nově alokovaná úplná cesta (g_free), NULL při chybě.
     * @return FR_OK; chyby jako f_stat; FR_NO_FILE i u adresáře.
     */
    extern FRESULT unicard_ff_host_path ( st_UNICARD_FF *vol, const char *path, char **host_path );

    /**
     * @brief Prvních 22 bajtů FILINFO tak, jak leží v paměti karty (little endian).
     *
     * +0 DWORD fsize, +4 WORD fdate, +6 WORD ftime, +8 BYTE fattrib,
     * +9 altname[13] (za ukončující nulou nuly).
     * @param fno Informace.
     * @param out Výstup 22 bajtů.
     */
    extern void unicard_ff_filinfo_pack22 ( const st_UNICARD_FF_FILINFO *fno, uint8_t out[22] );

    /**
     * @brief Převod znaku OEM na Unicode (FatFs ff_oem2uni).
     * @param oem Znak OEM.
     * @param cp Kódová stránka (852).
     * @return Znak Unicode, 0 = neplatný.
     */
    extern uint16_t unicard_ff_oem2uni ( uint16_t oem, unsigned cp );

    /**
     * @brief Převod znaku Unicode na OEM (FatFs ff_uni2oem).
     * @param uni Znak Unicode.
     * @param cp Kódová stránka (852).
     * @return Znak OEM, 0 = v kódové stránce není.
     */
    extern uint16_t unicard_ff_uni2oem ( uint32_t uni, unsigned cp );

    /**
     * @brief Převod znaku Unicode na velké písmeno (FatFs ff_wtoupper).
     * @param uni Znak.
     * @return Velké písmeno (nebo beze změny).
     */
    extern uint32_t unicard_ff_wtoupper ( uint32_t uni );


    /* ------------------------------------------------------------------
     * Stav pro snapshot (blok modulu, unicard_state.h)
     * ------------------------------------------------------------------ */

    /**
     * @brief Zapíše stav souboru do bloku stavu modulu.
     *
     * Zapíše, jestli je soubor otevřený, cestu relativně ke kořeni svazku
     * (jména hostitele), režim a příznak změny, ukazatel, velikost a údaje
     * adresářové položky. Data souboru nezapisuje (obsah SD není stav stroje).
     * @param fp Soubor.
     * @param out Výstup.
     */
    extern void unicard_ff_state_save_fil ( const st_UNICARD_FF_FIL *fp, GByteArray *out );

    /**
     * @brief Obnoví soubor podle bloku stavu (unicard_ff_state_save_fil()).
     *
     * Dosud otevřený `fp` zavře bez zápisu (unicard_ff_fil_forget()). Uložený
     * otevřený soubor znovu otevře na hostiteli bez zkrácení (`r+b` se zápisem,
     * jinak `rb`) a nastaví uložený ukazatel, velikost a adresářovou položku.
     * Cestu ověří unicard_ff_state_host_path() (jen soubor uvnitř svazku).
     * S Read-only SD, nebo když soubor na hostiteli nejde otevřít pro zápis,
     * se otevře jen pro čtení a příznaky FA_WRITE a změny se smažou (zápis
     * pak FR_DENIED). Na SD nic nezapíše. Před otevřením ověří, že stav mohl
     * vzniknout běžným přístupem karty: režim jen FA_READ, FA_WRITE a příznak
     * změny, `fptr` <= `objsize`, `dir_valid` 0 nebo 1; jinak FR_INT_ERR
     * a soubor se neotevře.
     * @param vol Připojený svazek.
     * @param fp Soubor.
     * @param r Kurzor bloku.
     * @return FR_OK (i pro uložený zavřený soubor); FR_NO_FILE, když soubor na
     *         hostiteli už nejde otevřít (pak zůstane zavřený); FR_INT_ERR při
     *         poškozeném nebo nekonzistentním bloku (soubor zůstane zavřený).
     */
    extern FRESULT unicard_ff_state_load_fil ( st_UNICARD_FF *vol, st_UNICARD_FF_FIL *fp, st_UNICARD_STATE_R *r );

    /**
     * @brief Ověří cestu z bloku stavu (snapshot, krok zpět) a vrátí úplnou cestu na hostiteli.
     *
     * Jediné místo pro všechny obnovované cesty (soubor, adresář, pracovní
     * adresář, obraz Quick Disku). Cesta musí být relativní ke kořeni svazku
     * ve tvaru, jak ji zapisuje stav (`a/b/c`): bez zpětného lomítka,
     * dvojtečky, lomítka na začátku, prázdných složek, `.` a `..`. Každá
     * složka musí existovat jako položka, kterou vidí běžný přístup karty
     * (výpis ff_scan: jméno, které FAT mít může, bez kolizí); adresářové
     * složky musí být adresáře, poslední podle `want_dir`. Nakonec se ověří
     * skutečný cíl po rozvinutí odkazů hostitele (symbolický odkaz, adresářové
     * propojení Windows, i v mezilehlých adresářích): musí ležet v kořeni
     * svazku. Rozhoduje identita souborů, ne text cest (E21 R02): kořen
     * (po rozvinutí odkazů) musí být cílem samým nebo jedním z předků
     * kanonické cesty cíle (Windows GetFinalPathNameByHandleW a ID souboru
     * na svazku, jinde realpath() a st_dev / st_ino); oddělovače ani velikost
     * písmen hostitele tak rozhodnutí neovlivní. Když identitu nejde zjistit,
     * cesta se odmítne. Odkaz s cílem uvnitř kořene projde jako při běžném
     * přístupu karty, s cílem mimo kořen se cesta odmítne. Ověření předchází
     * otevření objektu volajícím; záměnu odkazu nebo adresáře na hostiteli
     * mezi ověřením a otevřením nehlídá [omezení].
     * @param vol Připojený svazek.
     * @param rel Cesta z bloku ("" = kořen, jen s `want_dir`).
     * @param want_dir 1 = adresář, 0 = soubor.
     * @return Nově alokovaná úplná cesta (g_free), NULL = cesta odmítnutá
     *         nebo objekt neexistuje (nic se neotevře).
     */
    extern char* unicard_ff_state_host_path ( const st_UNICARD_FF *vol, const char *rel, int want_dir );

    /**
     * @brief Zapíše stav adresáře: otevřený, cesta relativně ke kořeni, pozice výpisu.
     * @param dp Adresář.
     * @param out Výstup.
     */
    extern void unicard_ff_state_save_dir ( const st_UNICARD_FF_DIR *dp, GByteArray *out );

    /**
     * @brief Obnoví adresář: znovu načte položky (stejné pořadí a aliasy, když se adresář
     *        na hostiteli nezměnil) a nastaví pozici výpisu.
     *
     * Dosud otevřený `dp` zavře.
     * @param vol Připojený svazek.
     * @param dp Adresář.
     * @param r Kurzor bloku.
     * Cestu ověří unicard_ff_state_host_path().
     * @return FR_OK; FR_NO_PATH, když adresář na hostiteli není nebo cesta
     *         neprojde kontrolou (zůstane zavřený); FR_INT_ERR při poškozeném bloku.
     */
    extern FRESULT unicard_ff_state_load_dir ( st_UNICARD_FF *vol, st_UNICARD_FF_DIR *dp, st_UNICARD_STATE_R *r );


#ifdef __cplusplus
}
#endif

#endif /* UNICARD_FF_H */
