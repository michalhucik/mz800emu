/**
 * @file instance_link.h
 * @brief Jeden běžící program na adresář nastavení a jméno programu: volba vedoucího procesu a předání zprávy.
 *
 * Vedoucí je první proces nad daným adresářem nastavení; drží zámek, který
 * systém uvolní i po pádu, a přijímá zprávy ostatních. Bez SDL a ImGui, bez
 * vláken. Převzato z programu mzdisk.
 *
 * - Windows: pojmenovaný mutex a skryté okno, zpráva `WM_COPYDATA`.
 * - Jinde: `<program>.lock` (flock()) a soket `<program>.sock` v adresáři nastavení.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#ifndef INSTANCE_LINK_H
#define INSTANCE_LINK_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif


/** @brief Jak dlouho spouštěný proces čeká na odpověď běžícího programu (ms). */
#define INSTANCE_LINK_TIMEOUT_MS 8000

/** @brief Jak dlouho odesílatel hledá příjem vedoucího, který právě vzniká nebo končí (ms). */
#define INSTANCE_LINK_FIND_MS 1000


/** @brief Největší zpráva v bajtech (pojistka proti cizím datům). */
#define INSTANCE_LINK_MSG_MAX ( 1024u * 1024u )


/** @brief Spojení vedoucího procesu (neprůhledné, vlastní ho volající). */
typedef struct st_INSTANCE_LINK st_INSTANCE_LINK;


/** @brief Výsledek instance_link_open(). */
typedef enum en_INSTANCE_LINK_ROLE {
    INSTANCE_LINK_LEADER = 0,     /**< Tento proces je vedoucí a přijímá zprávy. */
    INSTANCE_LINK_OTHER,          /**< Vedoucí už běží jinde. */
    INSTANCE_LINK_UNAVAILABLE     /**< Zámek nebo příjem nejde založit: procesy o sobě nevědí. */
} en_INSTANCE_LINK_ROLE;


/**
 * @brief Příjem zprávy ve vedoucím procesu.
 *
 * Na POSIX se volá z instance_link_poll(), na Windows při výběru zpráv oken, vždy
 * ve vlákně, které spojení založilo. Nesmí otevírat dialog ani čekat:
 * odesílatel na návrat čeká.
 *
 * @param data Zpráva (platí jen během volání).
 * @param size Délka v bajtech.
 * @param user Ukazatel z instance_link_open().
 * @return true = zpráva přijatá (odesílatel skončí), false = odmítnutá.
 */
typedef bool ( *instance_message_cb_t ) ( const void *data, size_t size, void *user );


/**
 * @brief Pokusí se stát vedoucím procesem adresáře nastavení.
 * @param config_dir Absolutní cesta adresáře (UTF-8).
 * @param program    Jméno programu (ASCII, součást jména zámku, nejvýš 32 znaků).
 * @param cb         Příjem zpráv.
 * @param user       Ukazatel pro @p cb; musí žít do instance_link_close().
 * @param link       Spojení, jen při INSTANCE_LINK_LEADER, jinak NULL; zavírá instance_link_close().
 * @return en_INSTANCE_LINK_ROLE.
 * @pre Na Windows vlákno, které pak vybírá zprávy oken.
 */
extern en_INSTANCE_LINK_ROLE instance_link_open ( const char *config_dir, const char *program, instance_message_cb_t cb, void *user,
                                                      st_INSTANCE_LINK **link );

/**
 * @brief Pošle zprávu vedoucímu procesu a počká na přijetí.
 *
 * Když příjem vedoucího do INSTANCE_LINK_FIND_MS nenajde (vedoucí mezitím
 * skončil), vrátí false a volající má zkusit instance_link_open() znovu. Na
 * Windows předá vedoucímu právo přenést své okno do popředí.
 *
 * @param config_dir Absolutní cesta adresáře (UTF-8), stejná jako u vedoucího.
 * @param program    Jméno programu, stejné jako u vedoucího.
 * @param data       Zpráva.
 * @param size       Délka v bajtech (> 0).
 * @param timeout_ms Nejdelší čekání na odpověď v ms.
 * @return true, když ji vedoucí přijal. Po false vypršením času ji vedoucí může zpracovat později.
 */
extern bool instance_link_send ( const char *config_dir, const char *program, const void *data, size_t size, int timeout_ms );

/**
 * @brief Vyřídí čekající zprávy; volá se každý průchod hlavní smyčkou.
 * @param link Spojení; NULL = nic.
 * @pre Na Windows vlákno vybírá zprávy všech svých oken (SDL_PumpEvents(), SDL_PollEvent()); zprávy doručí tento
 *      výběr a funkce sama nic nedělá.
 * @note Na POSIX vyřídí nejvýš jedno spojení a na zprávu, kterou odesílatel nedopoví, čeká nejvýš 0,25 s.
 */
extern void instance_link_poll ( st_INSTANCE_LINK *link );

/**
 * @brief Zruší spojení; další spuštěný proces se stane vedoucím.
 * @param link Spojení; NULL = nic.
 */
extern void instance_link_close ( st_INSTANCE_LINK *link );


#ifdef __cplusplus
}
#endif

#endif /* INSTANCE_LINK_H */
