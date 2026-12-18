/**
 * @file memext_file.h
 * @brief Soubory dialogů Load MemExt a Save MemExt (čisté funkce bez ImGui)
 *
 * Dialogy Load MemExt (memext_load_dialog.cpp) a Save MemExt
 * (memext_save_dialog.cpp) otevírají soubor jen přes tento modul: Load
 * zjišťuje velikost vybraného souboru (samotné čtení do paměti provede emu
 * vlákno, memext_request_load()), Save zapisuje volitelnou hlavičku MZF
 * a obsah paměti. Testy volají tytéž funkce bez souborového dialogu.
 *
 * Cesty jsou v UTF-8 a otevírají se g_fopen(), tedy nezávisle na locale
 * CRT. Modul nemá stav a lze ho volat z libovolného vlákna (data paměti
 * předává volající).
 */

#ifndef MEMEXT_FILE_H
#define MEMEXT_FILE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/** @brief Délka jména souboru v hlavičce MZF ve znacích (bez ukončovacího bajtu 0Dh). */
#define MEMEXT_FILE_MZF_NAME_LEN 16
/** @brief Délka komentáře v hlavičce MZF ve znacích. */
#define MEMEXT_FILE_MZF_COMMENT_LEN 104
/** @brief Velikost hlavičky MZF v bajtech. */
#define MEMEXT_FILE_MZF_HEADER_SIZE 128
/** @brief Bajt, který ukončuje jméno v hlavičce MZF (CR) a vyplňuje zbytek pole jména. */
#define MEMEXT_FILE_MZF_NAME_END 0x0D

    /**
     * @brief Hlavička MZF (128 bajtů), jak ji dialog Save MemExt zapisuje před data.
     *
     * Rozložení podle formátu MZF (mz800-knowledge
     * `public/reference/agent/formats/mzf.md`, oddíl "Struktura hlavičky", a
     * st_MZF_HEADER v `src/libs/mzf/mzf.h`): typ 00h, jméno 01h až 10h,
     * ukončovací bajt jména 11h, velikost těla 12h, adresa uložení 14h, adresa
     * spuštění 16h, komentář 18h až 7Fh. Vícebajtová pole jsou little endian;
     * struktura se zapisuje tak, jak leží v paměti, dialog tedy počítá
     * s little endian strojem (jako dřív).
     *
     * Do verze 2.0.7 včetně (a ve větvi ui-redesign před krokem S32) dialog
     * zapisoval jméno jen do 01h až 10h bez bajtu 0Dh a další pole o bajt
     * dřív (velikost 11h, adresy 13h a 15h, komentář 17h); poslední bajt
     * souboru 7Fh byl bajt paměti za strukturou o 127 bajtech. Takový soubor
     * není platný MZF.
     *
     * Invariant: sizeof(st_MEMEXT_MZF_HEADER) == MEMEXT_FILE_MZF_HEADER_SIZE
     * a pole leží na uvedených offsetech (struktura je bez výplně, hlídají to
     * statické kontroly v memext_file.c).
     */
#pragma pack(push, 1)
    typedef struct st_MEMEXT_MZF_HEADER
    {
        uint8_t type;                                 /**< 00h: typ souboru */
        char filename[MEMEXT_FILE_MZF_NAME_LEN];      /**< 01h: jméno souboru v Sharp MZ ASCII (zbytek MEMEXT_FILE_MZF_NAME_END) */
        uint8_t filename_end;                         /**< 11h: ukončení jména, vždy MEMEXT_FILE_MZF_NAME_END */
        uint16_t size;                                /**< 12h: velikost těla (dolních 16 bitů) */
        uint16_t start_addr;                          /**< 14h: adresa uložení */
        uint16_t exec_addr;                           /**< 16h: adresa spuštění */
        char comment[MEMEXT_FILE_MZF_COMMENT_LEN];    /**< 18h: komentář (zbytek nulami) */
    } st_MEMEXT_MZF_HEADER;
#pragma pack(pop)

    /**
     * @brief Vyplní hlavičku MZF pro Save MemExt.
     *
     * Celou strukturu nejdřív vynuluje, pak zapíše typ, velikost a adresy.
     * Jméno: převedené do Sharp MZ ASCII funkcí mzf_tools_set_fname()
     * (`src/libs/mzf`; malá písmena na kódy 90h až C0h, znak bez obrazu na
     * mezeru, nejvýš MEMEXT_FILE_MZF_NAME_LEN znaků, zbytek pole jména
     * a bajt 11h = MEMEXT_FILE_MZF_NAME_END); znak mimo ASCII z @p name
     * (UTF-8 z pole dialogu) dá jednu mezeru. mzf_tools_get_fname() pak
     * jméno vrátí v ASCII. Do kroku S33 se bajty jména zapisovaly bez
     * převodu (i ve 2.0.7). Komentář: nejvýš MEMEXT_FILE_MZF_COMMENT_LEN
     * bajtů @p comment beze změny, zbytek nulami.
     *
     * @param[out] hdr  Hlavička k vyplnění (nesmí být NULL).
     * @param type      Typ souboru (00h).
     * @param name      Jméno v UTF-8, řetězec ukončený nulou; NULL = prázdné jméno.
     * @param size      Velikost těla v bajtech; zapíše se dolních 16 bitů.
     * @param start     Adresa uložení.
     * @param exec      Adresa spuštění.
     * @param comment   Komentář, řetězec ukončený nulou; NULL = prázdný.
     * @post hdr->filename_end == MEMEXT_FILE_MZF_NAME_END.
     */
    void memext_file_mzf_header_init(st_MEMEXT_MZF_HEADER *hdr, uint8_t type, const char *name, uint32_t size,
                                     uint16_t start, uint16_t exec, const char *comment);

    /**
     * @brief Výsledek memext_file_save().
     */
    typedef enum en_MEMEXT_FILE_SAVE
    {
        MEMEXT_FILE_SAVE_OK = 0,         /**< hlavička (je-li) a všechna data zapsána */
        MEMEXT_FILE_SAVE_OPEN_FAILED,    /**< soubor nejde otevřít pro zápis (nic se nezapsalo) */
        MEMEXT_FILE_SAVE_SHORT_WRITE,    /**< zapsala se jen část dat (počet v *written) */
        MEMEXT_FILE_SAVE_IO_ERROR,       /**< chyba zápisu hlavičky nebo při zavření (plný disk); obsah souboru není úplný */
    } en_MEMEXT_FILE_SAVE;

    /**
     * @brief Zjistí, zda soubor jde otevřít pro čtení, a jeho délku.
     *
     * Otevře soubor g_fopen(path, "rb"), přesune se na konec (fseek) a délku
     * vezme z ftell(); soubor hned zavře. Stejně dialog Load MemExt dřív
     * zjišťoval velikost po výběru souboru i před zařazením nahrání.
     *
     * @param path     Cesta v UTF-8; NULL = soubor nejde otevřít.
     * @param[out] end Délka souboru v bajtech; -1, když soubor nejde otevřít
     *                 nebo přesun na konec selhal. Smí být NULL.
     * @return true = soubor se otevřel (i když délka vyšla -1).
     */
    bool memext_file_probe(const char *path, long *end);

    /**
     * @brief Zapíše volitelnou hlavičku MZF a data paměti do souboru.
     *
     * Soubor se otevře g_fopen(path, "wb") (existující se přepíše), zapíše se
     * @p hdr (128 bajtů) a pak @p size bajtů @p data. Soubor se vždy zavře;
     * chyba zápisu hlavičky nebo zavření je MEMEXT_FILE_SAVE_IO_ERROR.
     *
     * @param path         Cesta v UTF-8.
     * @param hdr          Hlavička MZF, NULL = bez hlavičky.
     * @param data         Data k zápisu (nejméně @p size bajtů); vlastní je volající.
     * @param size         Počet bajtů dat.
     * @param[out] written Počet zapsaných bajtů dat (0 při MEMEXT_FILE_SAVE_OPEN_FAILED). Smí být NULL.
     * @return Výsledek; při chybě otevření soubor nevznikne ani se nezmění.
     */
    en_MEMEXT_FILE_SAVE memext_file_save(const char *path, const st_MEMEXT_MZF_HEADER *hdr, const uint8_t *data, uint32_t size,
                                         uint32_t *written);

#ifdef __cplusplus
}
#endif

#endif /* MEMEXT_FILE_H */
