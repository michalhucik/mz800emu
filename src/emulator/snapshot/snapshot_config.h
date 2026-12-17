/**
 * @file snapshot_config.h
 * @brief Konfigurace snapshotů — INI integrace
 */

#ifndef SNAPSHOT_CONFIG_H
#define SNAPSHOT_CONFIG_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Zaregistruje sekci [SNAPSHOT], načte ji z INI a propaguje do g_snapshot_settings.
 *
 * Globální cfgroot_propagate se v emulátoru nevolá, proto modul sám volá
 * cfgmodule_parse + cfgmodule_propagate. Chybí-li sekce nebo soubor, platí
 * výchozí hodnoty elementů.
 *
 * @pre g_cfgmain existuje (volá cfgmain_init()).
 * @post g_snapshot_settings odpovídá INI (resp. výchozím hodnotám).
 * @note Volat jednou; vlákno: hlavní, před startem emulace.
 */
void snapshot_config_init(void);

/**
 * @brief Ochrání INI hodnotu nastavení, které snapshot přepsal jen pro běh.
 *
 * Volá se v loaderu komponenty po přepsání proměnné svázané s cfg
 * elementem. Najde element @p module_name / @p element_name v g_cfgmain
 * a připne mu @p ini_value (cfgelement_pin_save_value()): do INI se
 * uloží hodnota před načtením snapshotu, dokud uživatel nastavení sám
 * nezmění.
 *
 * @param module_name Název INI sekce (např. "FDC", "MEMEXT").
 * @param element_name Název klíče v sekci.
 * @param ini_value Hodnota proměnné před přepsáním snapshotem.
 *
 * @pre Proměnná už obsahuje hodnotu ze snapshotu; element je KEYWORD,
 *      BOOL nebo UNSIGNED se save handlerem na tuto proměnnou.
 * @post Neexistuje-li sekce nebo klíč, vypíše varování a nic nezmění.
 * @post Bez g_cfgmain (NULL) nedělá nic.
 * @note Vlákno: to, které načítá snapshot; save handler čte proměnnou
 *       bez zámku jako dosud.
 */
void snapshot_config_pin_ini_value(const char *module_name, const char *element_name, unsigned ini_value);

/**
 * @brief Zjistí volbu uživatele u nastavení, které mohl snapshot přepsat jen pro běh.
 *
 * @param module_name Název INI sekce.
 * @param element_name Název klíče v sekci.
 * @param value Současná hodnota proměnné svázané s klíčem.
 * @return Hodnota připnutá snapshot_config_pin_ini_value(), dokud proměnná
 *         drží hodnotu ze snapshotu; jinak @p value (uživatel nastavení
 *         změnil, nic připnuté není, klíč neexistuje nebo g_cfgmain je NULL).
 * @note Nic nemění. Vlákno jako snapshot_config_pin_ini_value().
 */
unsigned snapshot_config_user_value(const char *module_name, const char *element_name, unsigned value);

/**
 * @brief Zruší připnutí, když uživatel nastavení výslovně zvolil.
 *
 * Do INI se pak uloží hodnota proměnné, i když je shodná s hodnotou ze snapshotu
 * (samo by připnutí skončilo jen změnou proměnné).
 * @param module_name Název INI sekce.
 * @param element_name Název klíče v sekci; bez připnuté hodnoty nebo bez klíče nic nedělá.
 * @note Vlákno jako snapshot_config_pin_ini_value().
 */
void snapshot_config_unpin(const char *module_name, const char *element_name);

/**
 * @brief Po zásahu uživatele nebo příkazu MCP: zruší připnutí hodnot, které zásah změnil.
 *
 * Bez toho by se volba, kterou uživatel změní a pak vrátí na hodnotu ze
 * snapshotu (odpojí a znovu připojí řadič), do INI neuložila: při ukládání
 * by vypadala jako nezměněná. Volají ji společná místa všech zásahů
 * (device_request_poll() a zpracování příkazů dbgapi), zařízení ji volat
 * nemusí. Hodnota, které se zásah nedotkl, zůstane připnutá.
 *
 * Bez g_cfgmain (unit testy) nic nedělá. Cena je průchod registrovaných
 * prvků INI, háčky se nevolají.
 *
 * @note Emu vlákno (prvky vlastníka CFGOWNER_CORE), jako snapshot_config_pin_ini_value().
 */
void snapshot_config_note_user_change(void);

#ifdef __cplusplus
}
#endif

#endif /* SNAPSHOT_CONFIG_H */
