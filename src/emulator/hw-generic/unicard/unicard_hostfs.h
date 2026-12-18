/*
 * File:   unicard_hostfs.h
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
 * @file unicard_hostfs.h
 * @brief Souborové operace karty Unicard nad adresářem hostitele.
 *
 * Společná vrstva pro moduly firmwaru: SD karta je adresář hostitele
 * (kořen unicard_get_sd_root_dirpath()), cesty z emulovaného programu
 * prochází vězením (nesmí ven z kořene SD), pracovní adresář je
 * g_unicard.work_dir. Vrstva nezná žádnou verzi firmwaru; jak se jejími
 * výsledky plní odpovědi příkazů, rozhoduje modul firmwaru.
 *
 * Zápisové operace kontrolují režim jen pro čtení (unicard_test_readonly())
 * a ukončují osu historie kroku zpět (replay_hist_note_cut("unicard_sd")).
 *
 * Vlákna: jen emulátorové vlákno.
 */

#ifndef UNICARD_HOSTFS_H
#define UNICARD_HOSTFS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdio.h>
#include <stdint.h>
#include <time.h>
#include <glib.h>

#include "ff_result.h"
#include "ff_open_mode.h"
#include "unicard_sfn.h"  /* generátor FatFS 8.3 SFN aliasu */
#include "unicard_state.h"

/** @brief Největší délka jména v FILINFO včetně ukončovací nuly (FatFs `_MAX_LFN` + 1). */
#define _MAX_LFN    32


    /**
     * @brief Otevřený soubor cesty uc1 (soubor hostitele přes stdio).
     *
     * Nulová struktura = zavřený soubor. `size` platí jen s `size_valid` 1:
     * velikost souboru na disku podle posledního zjištění a vlastních zápisů.
     * Zjistí ji unicard_file_is_eof() a unicard_file_write() se zapnutou
     * rezervou, další zápisy ji drží, aby se u každého bajtu nehledal konec
     * souboru; zneplatní ji otevření, zavření, zkrácení, obnova ze snapshotu
     * a chyba zápisu.
     */
    typedef struct st_UNICARD_FILE {
        char *filepath;     /**< Cesta na kartě (alokuje baseui_tools_mem_alloc), NULL = zavřeno. */
        FILE *fh;           /**< Soubor hostitele, NULL = zavřeno. */
        uint8_t mode;       /**< Režim FatFs FA_* z otevření. */
        uint8_t size_valid; /**< 1 = `size` platí. */
        uint64_t size;      /**< Velikost souboru na disku (`size_valid` 1). */
    } st_UNICARD_FILE;


    /**
     * Informace o souboru/adresáři (mapování FatFS FILINFO).
     *
     * Slouží jako binární výstup příkazů cmdSTAT a cmdREADDIR. Layout
     * členů odpovídá tomu, co očekává guest SW přes data port:
     *   bytes 0-3:   fsize (DWORD, LE)
     *   bytes 4-5:   fdate (WORD, LE, FAT format: (year-1980)<<9 | month<<5 | day)
     *   bytes 6-7:   ftime (WORD, LE, FAT format: hour<<11 | min<<5 | sec/2)
     *   byte  8:     fattrib (AM_RDO/AM_HID/AM_SYS/AM_DIR/AM_ARC)
     *   bytes 9-21:  fname[13] (8.3 short jméno, 0x00 padded)
     *   byte  22:    strlen(lfname)
     *   bytes 23-N:  lfname[_MAX_LFN] (LFN, 0x00 padded; N = 22 + _MAX_LFN)
     *
     * Velikost serializovaného výstupu = 23 + _MAX_LFN bytů.
     */
    typedef struct st_UNICARD_FILINFO {
        uint32_t fsize;          /* velikost souboru v bytech */
        uint16_t fdate;          /* FAT date last modified */
        uint16_t ftime;          /* FAT time last modified */
        uint8_t fattrib;         /* atribut bity (AM_*) */
        char fname[13];          /* 8.3 jméno s 0x00 terminátorem */
        uint8_t lfn_strlen;      /* délka lfname (0..29) */
        char lfname[_MAX_LFN];   /* dlouhé jméno (LFN) */
    } st_UNICARD_FILINFO;


    /* FAT atribut bity (kompatibilní s FatFS AM_*) */
#define UNICARD_AM_RDO  0x01     /* Read-only */
#define UNICARD_AM_HID  0x02     /* Hidden */
#define UNICARD_AM_SYS  0x04     /* System */
#define UNICARD_AM_DIR  0x10     /* Directory */
#define UNICARD_AM_ARC  0x20     /* Archive */

    /**
     * @brief Změní pracovní adresář karty (g_unicard.work_dir).
     *
     * @param dirpath Cesta na SD (UTF-8), absolutní nebo relativní k pracovnímu adresáři.
     * @return FR_OK, nebo FR_NO_PATH: cesta neexistuje, vede mimo SD nebo
     *         ukazuje na soubor (f_chdir ve FatFs vrací totéž). Při chybě se
     *         pracovní adresář nezmění.
     */
    extern FRESULT unicard_chdir ( char *dirpath );
    extern int unicard_get_cwd ( FRESULT *ff_res, char *buff, int buff_size );

    extern void unicard_file_init ( st_UNICARD_FILE *file );
    extern FRESULT unicard_file_open ( st_UNICARD_FILE *file, char *filepath, uint8_t fa_mode );
    extern FRESULT unicard_file_close ( st_UNICARD_FILE *file );
    extern FRESULT unicard_file_read ( st_UNICARD_FILE *file, uint8_t *buff, uint32_t buff_size, uint32_t *read_len );

    /**
     * @brief Zápis dat do otevřeného souboru (cesta firmwaru uc1).
     *
     * Zápis, který by zvětšil soubor a načal rezervu volného místa na disku
     * (unicard_sd_reserve_allow()), se zkrátí (`write_len` < `buff_size`,
     * jako plná karta). Růst zahrnuje i mezeru mezi koncem souboru
     * a pozicí za ním; zapíše se nejvýš do nejzazšího povoleného konce
     * (při pozici za ním nic, FR_OK s `write_len` 0).
     *
     * @param file         otevřený soubor (unicard_file_open())
     * @param buff         data k zápisu (aspoň @p buff_size bajtů)
     * @param buff_size    požadovaný počet bajtů
     * @param[out] write_len skutečně zapsaný počet bajtů
     *
     * @retval FR_OK            úspěch (i částečný zápis vrací FR_OK; volající
     *                          ověří write_len == buff_size pro úplnost)
     * @retval FR_INVALID_PARAMETER soubor není otevřený
     * @retval FR_DISK_ERR      fwrite chyba, nebo selhalo měření volného místa
     *                          se zapnutou rezervou
     */
    extern FRESULT unicard_file_write ( st_UNICARD_FILE *file, const uint8_t *buff, uint32_t buff_size, uint32_t *write_len );

    /**
     * Sync otevřeného souboru (flush + OS-level sync).
     */
    extern FRESULT unicard_file_sync ( st_UNICARD_FILE *file );

    /**
     * Zkrácení otevřeného souboru na aktuální pozici (ftell).
     * Implementováno přes _chsize_s (Windows) nebo ftruncate (POSIX).
     *
     * Pozice za koncem souboru soubor prodlouží (nuly); se zapnutou
     * rezervou volného místa jen tehdy, vejde-li se celý růst nad rezervu.
     *
     * @retval FR_OK            hotovo
     * @retval FR_INVALID_PARAMETER soubor není otevřený
     * @retval FR_WRITE_PROTECTED zapnuté Read-only SD
     * @retval FR_DENIED        prodloužení by načalo rezervu (soubor beze změny)
     * @retval FR_DISK_ERR      chyba hostitele nebo měření místa se zapnutou rezervou
     */
    extern FRESULT unicard_file_truncate ( st_UNICARD_FILE *file );
    extern int unicard_file_is_open ( st_UNICARD_FILE *file );

    /**
     * @brief Stojí ukazatel na konci souboru (bit 5 stavového bajtu firmwaru uc1)?
     *
     * Firmware rev. 60 bit počítá jako `fsize == fptr` (emu_MZFREPO.c), je
     * tedy 1 hned po přečtení posledního bajtu, po zápisu na konec i u prázdného
     * souboru, ne až po čtení za konec. Pozice za koncem (fseek ji dovolí,
     * FatFs při čtení ne) platí také jako konec.
     *
     * Poprvé po otevření zjistí velikost souboru přes fseek (pozici vrátí),
     * dál ji bere z paměti (`size`).
     * @param file Soubor.
     * @return EXIT_SUCCESS = na konci; EXIT_FAILURE = před koncem, soubor
     *         zavřený nebo chyba hostitele.
     */
    extern int unicard_file_is_eof ( st_UNICARD_FILE *file );

    /**
     * Aktuální pozice ukazatele v otevřeném souboru.
     * Vrací 0 pokud soubor není otevřený (file->fh == NULL) nebo ftell selže.
     */
    extern uint32_t unicard_file_tell ( st_UNICARD_FILE *file );

    /**
     * Změna pozice ukazatele v otevřeném souboru.
     *
     * Módy (kompatibilní s firmware do_cmdSEEK):
     *   0 (SET):      offset přímo - fseek(fh, offset, SEEK_SET)
     *   1 (END):      f_size(file) - offset (offset = vzdálenost OD KONCE)
     *   2 (REL_UP):   tell(fh) + offset
     *   3 (REL_DOWN): tell(fh) - offset
     *
     * @retval FR_OK              úspěch
     * @retval FR_INVALID_PARAMETER neplatný mode nebo zavřený soubor
     * @retval FR_DISK_ERR        fseek/ftell selhalo
     */
    extern FRESULT unicard_file_seek ( st_UNICARD_FILE *file, uint8_t mode, uint32_t offset );

    /**
     * Velikost otevřeného souboru v bytech. Implementováno přes
     * fseek SEEK_END + ftell + fseek zpět. Vrací 0 pokud soubor není
     * otevřený.
     */
    extern uint32_t unicard_file_size ( st_UNICARD_FILE *file );

    /**
     * @brief Zapíše stav souboru do bloku stavu modulu (snapshot).
     *
     * Otevřený, cesta relativně ke kořeni SD (`filepath`), pozice a bit konce
     * souboru (unicard_file_is_eof(); při obnově se nečte, plyne z pozice).
     * Data souboru nezapisuje.
     * @param file Soubor.
     * @param out Výstup.
     */
    extern void unicard_file_state_save ( st_UNICARD_FILE *file, GByteArray *out );

    /**
     * @brief Obnoví soubor podle bloku stavu (unicard_file_state_save()).
     *
     * Dosud otevřený soubor zavře (bez zápisu: hostitelský soubor jen zavře).
     * Uložený otevřený soubor znovu otevře bez zkrácení (`r+b` s FA_WRITE
     * v `fa_mode`, jinak `rb`) a nastaví pozici. Na SD nic
     * nezapíše a osu historie neukončí.
     * @param file Soubor.
     * @param r Kurzor bloku.
     * @param fa_mode Režim, ve kterém modul soubor otevřel (bit FA_WRITE).
     * @return FR_OK (i pro uložený zavřený soubor); FR_NO_FILE, když soubor na
     *         hostiteli už nejde otevřít; FR_INT_ERR při poškozeném bloku.
     */
    extern FRESULT unicard_file_state_load ( st_UNICARD_FILE *file, struct st_UNICARD_STATE_R *r, uint8_t fa_mode );

    /**
     * Informace o volném prostoru SD root volume (unicard_sd_free_sectors()
     * nad kořenem SD z INI).
     *
     * Reálná Unicard počítá v FAT clusterech/sektorech (1 sektor = 512 B).
     * Emulace převede výsledek statvfs / GetDiskFreeSpaceExW (cesta kořene
     * SD v UTF-8 převedená do UTF-16) na byty / 512 jako přibližný ekvivalent.
     *
     * @param[out] total_sect   celkový počet 512B "sektorů"
     * @param[out] free_sect    počet volných 512B "sektorů" po odečtení rezervy
     *                          (`[UNICARD] sd_min_free_mb`)
     * @retval FR_OK            úspěch
     * @retval FR_DISK_ERR      OS volání selhalo
     */
    extern FRESULT unicard_get_volume_info ( uint32_t *total_sect, uint32_t *free_sect );

    /**
     * @brief Měření místa na disku hostitele (náhrada pro testy).
     * @param root Adresář na měřeném disku (UTF-8).
     * @param[out] avail Bajty dostupné tomuto procesu (Windows
     *             lpFreeBytesAvailableToCaller, POSIX f_bavail * f_frsize).
     * @param[out] total Celková velikost disku v bajtech.
     * @return 0 = změřeno, jinak chyba.
     */
    typedef int (*unicard_sd_free_fn_t) ( const char *root, uint64_t *avail, uint64_t *total );

    /**
     * @brief Nahradí měření místa na disku (jen testy).
     * @param fn Funkce, NULL = systémové měření.
     * @pre Emu vlákno.
     */
    extern void unicard_sd_set_free_fn ( unicard_sd_free_fn_t fn );

    /**
     * @brief Rezerva volného místa (`[UNICARD] sd_min_free_mb`) v bajtech.
     * @return 0 = rezerva vypnutá.
     */
    extern uint64_t unicard_sd_reserve_bytes ( void );

    /**
     * @brief Nejvýš kolik bajtů růstu přidělí jedno měření místa (rozpočet růstu).
     *
     * Měření volného místa stojí desítky až stovky mikrosekund; firmware uc1
     * zapisuje po jednom bajtu. Měření proto přidělí rozpočet až do této
     * velikosti (nikdy víc, než bylo nad rezervou volné), další růst ho
     * čerpá bez měření a nové měření přijde, až rozpočet nestačí. Místo,
     * které mezitím obsadí jiné programy, může rezervu zmenšit nejvýš o tuto
     * hodnotu. Data v bufferu stdio otevřeného souboru se do měření
     * promítnou až po jeho vyprázdnění (odchylka nejvýš velikost bufferu).
     * Zápis uc1 po bajtech: 64 KiB v testu za 0,37 s místo 7 s s měřením
     * u každého bajtu (bez rezervy 0,32 s; build Debug, Windows).
     */
#define UNICARD_SD_GROW_BUDGET ( 256u * 1024u )

    /**
     * @brief Zahodí rozpočet růstu (příští růst změří místo znovu).
     *
     * Volá unicard_sd_set_free_fn(); změnu kořene nebo rezervy pozná
     * unicard_sd_reserve_allow() sama.
     * @pre Emu vlákno.
     */
    extern void unicard_sd_budget_reset ( void );

    /**
     * @brief Kolik smí zápis karty zvětšit obsazené místo na disku, aby nenačal rezervu.
     *
     * Měří se po blocích, jak je karta posílá, ne podle ohlášené délky
     * souboru; jedno měření přidělí rozpočet nejvýš UNICARD_SD_GROW_BUDGET
     * bajtů pro další růst (stejný kořen a stejná rezerva). Rezerva vypnutá = `*allowed` =
     * `grow` bez měření.
     * @param root Adresář na disku SD (kořen svazku).
     * @param grow Požadované zvětšení v bajtech.
     * @param[out] allowed Povolené zvětšení (0 až `grow`; 0 = disk pod rezervou, jako plná karta).
     * @retval FR_OK Změřeno (nebo rezerva vypnutá).
     * @retval FR_DISK_ERR Měření selhalo se zapnutou rezervou (`*allowed` = 0).
     */
    extern FRESULT unicard_sd_reserve_allow ( const char *root, uint64_t grow, uint64_t *allowed );

    /**
     * @brief Velikost a volné místo disku SD v 512B sektorech, volné místo po odečtení rezervy.
     *
     * Volné = max(0, dostupné tomuto procesu - rezerva), obojí ořezané na
     * 0xFFFFFFFF sektorů.
     * @param root Adresář na disku SD.
     * @param[out] total_sect Celkem.
     * @param[out] free_sect Volné.
     * @retval FR_OK Změřeno.
     * @retval FR_DISK_ERR Měření selhalo (výstupy 0).
     */
    extern FRESULT unicard_sd_free_sectors ( const char *root, uint32_t *total_sect, uint32_t *free_sect );

    /**
     * Vytvoření adresáře v SD root.
     *
     * @retval FR_OK             úspěch
     * @retval FR_EXIST          adresář/soubor s tímto jménem už existuje
     * @retval FR_DISK_ERR       g_mkdir selhal
     */
    extern FRESULT unicard_mkdir ( const char *path );

    /**
     * Smazání souboru nebo prázdného adresáře.
     *
     * Pro neprázdný adresář volání selže (g_remove vrací non-zero, mapování
     * na FR_DENIED). Pokud cesta neexistuje, vrací FR_NO_FILE.
     *
     * @retval FR_OK
     * @retval FR_NO_FILE        cesta neexistuje
     * @retval FR_DENIED         nelze smazat (např. neprázdný dir)
     */
    extern FRESULT unicard_unlink ( const char *path );

    /**
     * Přejmenování / přesun souboru nebo adresáře v SD root.
     *
     * Cross-FS přesun by selhal s FR_DENIED, ale v praxi jsou oba paths
     * pod SD root (stejné FS), takže g_rename vždy uspěje pokud target
     * neexistuje.
     *
     * @retval FR_OK
     * @retval FR_NO_FILE        zdroj neexistuje
     * @retval FR_EXIST          cíl už existuje
     * @retval FR_DENIED         g_rename selhal z jiného důvodu
     */
    extern FRESULT unicard_rename ( const char *old_path, const char *new_path );

    /**
     * Nastavení časové značky souboru/adresáře.
     *
     * Vstupní 6 bytů odpovídá UNIMGR cmdUTIME formátu:
     *   fat_dt[0]: D (1..31)
     *   fat_dt[1]: M (1..12)
     *   fat_dt[2]: Y - 1980 (0..127)
     *   fat_dt[3]: H (0..23)
     *   fat_dt[4]: M (0..59)
     *   fat_dt[5]: S (0..59)
     *
     * Datum a čas se berou jako místní čas hostitele (mktime() s posunem
     * letního času platným v den souboru). Nastaví čas posledního přístupu
     * i změny; čas vytvoření (Windows) se nemění. Implementováno přes
     * utime() (POSIX) / SetFileTime() v UTC s cestou převedenou z UTF-8
     * do UTF-16 (Windows; ne _wutime(), ta v msvcrt.dll posouvá čas
     * o hodinu, když den souboru a dnešek leží v jiném období letního
     * času). FAT sekundová granularita 2s je převedena na POSIX 1s (ztráta
     * precision je tolerovatelná).
     *
     * @retval FR_OK             úspěch
     * @retval FR_NO_FILE        cesta neexistuje
     * @retval FR_INVALID_PARAMETER neplatná hodnota datumu/času
     * @retval FR_DISK_ERR       zápis času selhal (utime / SetFileTime)
     */
    extern FRESULT unicard_utime ( const char *path, const uint8_t fat_dt[6] );

    /**
     * No-op stub pro chmod (FAT atribut bity nelze 1:1 mapovat na POSIX
     * mode). Validuje vstup a vrací FR_OK pokud cesta existuje.
     *
     * Důvod: hostitelský FS nedokáže zachovat AM_RDO/AM_HID/AM_SYS/AM_ARC
     * mezi spuštěními bez shadow metadata souboru. Pro hlavní use case
     * (CP/M na FAT) je akceptovatelné. Pokud bude potřeba, lze v budoucnu
     * přepnout na shadow file v adresáři SD root.
     *
     * @retval FR_OK             úspěch (i když atributy nebyly změněny)
     * @retval FR_NO_FILE        cesta neexistuje
     */
    extern FRESULT unicard_chmod ( const char *path, uint8_t attr, uint8_t mask );

    /**
     * Bezpečné vyhodnocení emu-supplied cesty proti SD root jailu.
     *
     * Vstupní cesta z emulovaného Z80 programu se normalizuje (sloučení
     * "..", ".", "//" segmentů, konverze backslash na forward slash) a
     * vyhodnotí proti SD root adresáři. Pokud by normalizovaná cesta
     * vedla mimo SD root (tj. emu poslal víc ".." segmentů než kolik
     * jich může absorbovat zanoření work_dir), funkce zaloguje g_warning
     * s detaily pokusu a vrátí NULL.
     *
     * Implementace:
     *   1. Doplnění work_dir pokud emu_path nezačíná '/'
     *   2. Detekce escape: počet ".." segmentů > počet skutečných úrovní
     *   3. Build absolutní cesty SD_root + normalized
     *
     * @param emu_path  Cesta z emulovaného programu (relativní nebo
     *                  začínající '/' = SD-rooted, NE absolutní v
     *                  hostitelském FS). NULL nebo prázdný řetězec
     *                  ekvivalent SD rootu.
     * @return  Nově alokovaná absolutní cesta v rámci SD root, nebo
     *          NULL pokud cesta opouští jail. Volající vlastní výsledek
     *          a musí ho uvolnit přes baseui_tools_mem_free().
     */
    extern char* unicard_jail_resolve ( const char *emu_path );

    /**
     * Vyhodnocení emu-supplied cesty proti jailu s vrácením i naked
     * (= relativní k SD root) podoby cesty.
     *
     * Stejné chování jako unicard_jail_resolve, ale navíc vrací
     * normalizovanou relativní podobu (vede vždy zpod '/' = SD root).
     * Některá call sites tu potřebují pro uložení do struktur
     * (st_UNICARD_FILE.filepath, st_UNICARD_DIR.dirpath, work_dir).
     *
     * @param emu_path     Vstupní cesta z emulovaného programu.
     * @param[out] naked   Naplněno naked cestou pokud return != NULL.
     *                     Caller vlastní (baseui_tools_mem_free).
     * @return  Absolutní cesta v SD root nebo NULL při escape. Při
     *          NULL je *naked taky NULL.
     */
    extern char* unicard_jail_resolve_with_naked ( const char *emu_path, char **naked );

    /**
     * Test "soft" jail bez logování (pro speciální call sites, např.
     * dir_read kde sestavujeme cestu z DIR struct a chceme jen
     * abort flag).
     *
     * @return  TRUE pokud kombinovaná cesta zůstává uvnitř SD root.
     */
    extern int unicard_jail_check_inside ( const char *naked_path );


    /**
     * @brief Převod času hostitele (time_t) na datum a čas FAT.
     *
     * Datum FAT: (rok - 1980) << 9 | měsíc << 5 | den; čas FAT:
     * hodina << 11 | minuta << 5 | sekunda / 2. Rok mimo 1980 až 2107
     * se ořízne na mez; selhání localtime dá 1. 1. 1980 00:00:00.
     *
     * @param t Čas hostitele.
     * @param[out] fdate Datum FAT.
     * @param[out] ftime Čas FAT.
     */
    extern void unicard_hostfs_time_to_fat ( time_t t, uint16_t *fdate, uint16_t *ftime );

    /**
     * @brief Jména položek adresáře hostitele seřazená bez ohledu na velikost písmen.
     *
     * Skutečná karta vrací položky v pořadí, v jakém leží v adresáři FAT. To
     * adresář hostitele nezná a pořadí, v jakém ho vrátí systém, je v Linuxu
     * prakticky náhodné; podle jména je stálé a všude stejné
     * (baseui_tools_name_sort()). Adresáře a soubory jsou mezi sebou,
     * "." a ".." seznam nemá.
     *
     * @param dir_full Hostitelská cesta k adresáři (UTF-8).
     * @param[out] err Chyba otevření; NULL = nezajímá.
     * @return Pole jmen ukončené NULL (g_strfreev()); NULL = adresář nejde otevřít.
     */
    extern char **unicard_hostfs_dir_names ( const char *dir_full, GError **err );

    /**
     * @brief Spočítá FatFS 8.3 alias souboru @p basename v adresáři @p dir_full.
     *
     * Projde hostitelský adresář @p dir_full ve stejném pořadí jako výpis
     * adresáře a inkrementálně buduje kolizní kontext, takže ~N číslo aliasu
     * @p basename odpovídá tomu, co vrátí výpis téhož adresáře. Když adresář
     * nejde projít nebo @p basename není mezi položkami (např. STAT na samotný
     * adresář), spadne na výpočet bez kolizního kontextu.
     *
     * @param dir_full     hostitelská cesta k adresáři (UTF-8)
     * @param basename     hledané jméno (UTF-8)
     * @param style        varianta FatFs, podle které se alias tvoří
     * @param out          výstup min. 13 bajtů; NUL-terminovaný 8.3 alias nebo ""
     * @param out_has_lfn  volitelný (může být NULL); TRUE pokud má soubor LFN
     * @pre dir_full, basename, out != NULL.
     * @post out obsahuje NUL-terminovaný řetězec délky 0..12.
     */
    extern void unicard_hostfs_sfn_in_dir ( const char *dir_full, const char *basename,
                                            en_UNICARD_SFN_STYLE style, char out[13],
                                            gboolean *out_has_lfn );

#ifdef __cplusplus
}
#endif

#endif /* UNICARD_HOSTFS_H */
