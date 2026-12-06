/**
 * @file snap_unicard.c
 * @brief Snapshot handler: Unicard — uložení a načtení stavu Unicardu
 *
 * Připojení (connected) a emulovaný firmware jsou stav stroje: snapshot
 * je obnoví pro běh, INI ([UNICARD] connected, fw_version) si drží volbu
 * uživatele (snapshot_config_pin_ini_value).
 *
 * Firmware se ukládá identifikátorem z registru (`fw_id`, unicard_fw.h)
 * a u firmwaru se starým kódem i jako `fw_emulated` (0 = uc1, 1 = uc3),
 * aby snapshot načetly i starší verze emulátoru. Načtení dává přednost
 * `fw_id`; snapshot bez něj (starší verze) se čte přes `fw_emulated`.
 *
 * Stav karty (E8): připojená karta s firmwarem, který stav ukládá
 * (st_UNICARD_FW_DESC.state_save), zapíše neprůhledný blok modulu do
 * `devices/unicard_fw.bin` a v XML `fw_state` = 1 (jinak 0). Snapshot
 * s prvkem `fw_state` se načte přes unicard_state_apply_ex() (s připojením
 * z doby před načtením kvůli Quick Disku karty, E24c C): dosavadní
 * firmware zavře soubory bez zápisu, karta dostane stav z bloku (rozpracovaný
 * příkaz, otevřené soubory a adresáře, cache, ...). Blok platí jen pro
 * firmware, který ho zapsal: neznámý firmware (není v sestavení) nebo
 * firmware, který na stroji neexistuje, se nahradí výchozím firmwarem stroje
 * ve stavu po zapnutí a vypíše se varování. Snapshot bez `fw_state`
 * (starší verze) se načte jako dřív: nastaví se jen připojení, firmware
 * a pracovní adresář, stav modulu zůstane.
 * Platí i pro checkpointy kroku zpět (stejné handlery).
 *
 * Každé načtení (i snapshot bez prvku karty nebo bez `fw_state`) nejdřív
 * zruší záznam o obrazu RAM disku, který karta odmítla
 * (unicard_ramdisk_refused_clear(), E25c K3).
 *
 * Stroj bez modulu firmwaru (unicard_available() = 0, E19 R04): uloží se
 * odpojená karta s prázdným `fw_id`; načtení kartu nechá odpojenou a stav
 * karty ze snapshotu zahodí.
 *
 * Volba automatické výměny obrazu Quick Disku karty (`qd_auto_change`, E9d)
 * mění chování stroje: snapshot ji obnoví pro běh, INI ([UNICARD]
 * qd_auto_change) si drží volbu uživatele. Snapshot bez prvku (starší
 * verze) = zapnuto (výchozí, chování karty).
 *
 * Zavádění zavaděčem karty SROM (E18): volba `boot_srom` a hodnota platná do
 * resetu MZ `boot_srom_active` mění chování stroje (po resetu, u připojení);
 * snapshot je obnoví pro běh, INI ([UNICARD] boot_srom) si drží volbu
 * uživatele. Snapshot bez prvků (starší verze) = obě 1: dřívější verze
 * zaváděly zavaděčem SROM vždy, přehrání a krok zpět tak běží jako při
 * nahrávání. Na stroji s ROM diskem (CFG_HWEXT_HAVE_ROMDISK, plán R1) volbu
 * `boot_srom` = ROM Disk ve stavu Unicard nastavuje snap_romdisk.c (i pro
 * starší snapshot); tady jen `boot_srom_active`. Prvek `boot_srom` se dál
 * zapisuje kvůli starším verzím.
 *
 * Skrývání prázdné mechaniky A před IPL (`fdc_hide_empty` a platná hodnota
 * `fdc_hide_empty_active`, 2026-12-06) snapshot obnoví pro běh, INI
 * ([UNICARD] fdc_hide_empty) si drží volbu uživatele. Snapshot bez prvků
 * (starší verze, mz800new do `4604bd8c6` včetně) s firmwarem, který lež má
 * (popisovač `fdc_hide_empty`, uc3 0.37) = obě 1: dřívější verze skrývaly
 * prázdnou mechaniku A vždy, nezávisle na `boot_srom`, takže přehrání
 * a krok zpět běží jako při nahrávání. U ostatních firmwarů zůstanou
 * hodnoty pro běh beze změny (volba na ně nemá vliv).
 */

#include "snapshot/snapshot_mgr.h"
#include "snapshot/snapshot_xml.h"
#include "snapshot/snapshot_config.h"

#include <stdio.h>
#include <string.h>
#include <glib.h>

#include "hw-generic/unicard/unicard.h"
#include "hw-generic/unicard/unicard_net_host.h"
#include "snapshot/snapshot_media.h"
#include "emulator/mzarch/mzarch_platform.h"


static en_SNAPSHOT_RESULT snap_unicard_save(st_SNAPSHOT_CONTEXT *ctx)
{
    snapshot_xml_writer_t *w = snapshot_xml_writer_new();
    snapshot_xml_write_header(w);

    snapshot_xml_open_element(w, "unicard_state");

    /* Stav připojení */
    snapshot_xml_write_uint(w, "connected", (unsigned)g_unicard.connected);

    /* Emulovaný firmware. Chování repozitáře závisí na firmwaru; pokud
     * bychom ho při loadu nepoznali, Z80 by viděl mismatch mezi původní
     * simulací a aktuální. */
    const st_UNICARD_FW_DESC *fw = unicard_get_fw();
    /* Stroj bez modulu firmwaru (unicard_available() = 0): karta odpojená,
     * prázdný identifikátor. */
    snapshot_xml_write_string(w, "fw_id", fw ? fw->id : "");
    if (fw && fw->legacy_code >= 0)
        snapshot_xml_write_uint(w, "fw_emulated", (unsigned)fw->legacy_code);

    /* Pracovní adresář (může být NULL) */
    snapshot_xml_write_string(w, "work_dir",
                              g_unicard.work_dir ? g_unicard.work_dir : "");

    /* Automatická výměna obrazu Quick Disku karty (E9d) */
    snapshot_xml_write_uint(w, "qd_auto_change", (unsigned)unicard_get_qd_auto_change());

    /* Zavaděč SROM (E18): volba a hodnota platná do resetu MZ */
    snapshot_xml_write_uint(w, "boot_srom", (unsigned)unicard_get_boot_srom());
    snapshot_xml_write_uint(w, "boot_srom_active", (unsigned)unicard_get_boot_srom_active());
    /* Skrývání prázdné mechaniky A před IPL: volba a hodnota platná do resetu MZ */
    snapshot_xml_write_uint(w, "fdc_hide_empty", (unsigned)unicard_get_fdc_hide_empty());
    snapshot_xml_write_uint(w, "fdc_hide_empty_active", (unsigned)unicard_get_fdc_hide_empty_active());

    /* Stav karty (blok modulu, E8) */
    GByteArray *blob = unicard_state_blob();
    snapshot_xml_write_uint(w, "fw_state", blob ? 1u : 0u);

    snapshot_xml_close_element(w); /* unicard_state */

    char *xml = snapshot_xml_writer_finish(w);
    en_SNAPSHOT_RESULT res = snapshot_io_write_xml(ctx->io, "devices/unicard.xml", xml);
    g_free(xml);
    if (res == SNAPSHOT_OK && blob)
        res = snapshot_io_write_bin(ctx->io, "devices/unicard_fw.bin", blob->data, blob->len);
    if (blob) g_byte_array_unref(blob);

    return res;
}


static en_SNAPSHOT_RESULT snap_unicard_load(st_SNAPSHOT_CONTEXT *ctx)
{
    /* Síť karty: spojení hostitele se uložit nedají a načtený stav na ně
     * nenavazuje - výpadek (TCP_FAILED reset, DNS_FAIL) v příštím B_f
     * (pravidlo výpadku, O9). Načtení záznamem vstupů (start, checkpoint,
     * krok zpět) si stav sítě vede samo (replay.c). */
    if (!snapshot_media_is_replay_load()) unicard_net_host_outage();

    /* Stav karty dává snapshot: záznam o obrazu RAM disku, který karta
     * odmítla před načtením, neplatí v žádné větvi níž (se stavem firmwaru
     * i bez něj, i bez prvku karty; E25c K3). */
    unicard_ramdisk_refused_clear();

    /* Unicard entry je volitelný */
    if (!snapshot_io_entry_exists(ctx->io, "devices/unicard.xml")) {
        return SNAPSHOT_OK;
    }

    char *xml = NULL;
    en_SNAPSHOT_RESULT res = snapshot_io_read_xml(ctx->io, "devices/unicard.xml", &xml);
    if (res != SNAPSHOT_OK) {
        SNAP_ERR("unicard", "Cannot load devices/unicard.xml");
        return res;
    }

    snapshot_xml_reader_t *r = snapshot_xml_reader_new(xml);
    g_free(xml);

    if (!r) {
        SNAP_ERR("unicard", "Parse error in devices/unicard.xml");
        return SNAPSHOT_ERR_XML_PARSE;
    }

    if (!snapshot_xml_enter_element(r, "unicard_state")) {
        SNAP_ERR("unicard", "Missing element unicard_state");
        snapshot_xml_reader_free(r);
        return SNAPSHOT_ERR_XML_PARSE;
    }

    /* Stav připojení */
    unsigned uval;
    unsigned ini_connected = (unsigned)g_unicard.connected;
    const st_UNICARD_FW_DESC *cur_fw = unicard_get_fw();
    unsigned ini_fw = (cur_fw && cur_fw->legacy_code >= 0) ? (unsigned)cur_fw->legacy_code : 0;
    if (snapshot_xml_read_uint(r, "connected", &uval))
        g_unicard.connected = (en_UNICARD_CONNECTION)uval;
    snapshot_config_pin_ini_value("UNICARD", "connected", ini_connected);

    /* Výměna obrazu QD karty jen pro běh - INI hodnota se připne; bez prvku zapnuto. */
    unsigned ini_qd_auto_change = (unsigned)unicard_get_qd_auto_change();
    unsigned qd_auto_change = 1;
    snapshot_xml_read_uint(r, "qd_auto_change", &qd_auto_change);
    unicard_set_qd_auto_change(qd_auto_change ? 1 : 0);
    snapshot_config_pin_ini_value("UNICARD", "qd_auto_change", ini_qd_auto_change);

    /* Zavaděč SROM jen pro běh - INI hodnota se připne; bez prvků 1 a 1
     * (starší verze zaváděly zavaděčem SROM vždy). */
    unsigned ini_boot_srom = (unsigned)unicard_get_boot_srom();
    unsigned boot_srom = 1, boot_srom_active = 1;
    snapshot_xml_read_uint(r, "boot_srom", &boot_srom);
    snapshot_xml_read_uint(r, "boot_srom_active", &boot_srom_active);
#if CFG_HWEXT_HAVE_ROMDISK
    /* volbu boot_srom (ROM Disk ve stavu Unicard) nastaví snap_romdisk.c */
    (void)ini_boot_srom;
#else
    g_unicard.boot_srom = boot_srom ? 1 : 0;
    snapshot_config_pin_ini_value("UNICARD", "boot_srom", ini_boot_srom);
#endif
    g_unicard.boot_srom_active = boot_srom_active ? 1 : 0;
    /* Skrývání prázdné mechaniky A jen pro běh - INI se připne. Bez prvků
     * (starší snapshot) rozhodne firmware níž, až je známý. */
    unsigned ini_fdc_hide = (unsigned)unicard_get_fdc_hide_empty();
    unsigned fdc_hide = 0, fdc_hide_active = 0;
    const bool have_fdc_hide = snapshot_xml_read_uint(r, "fdc_hide_empty", &fdc_hide);
    const bool have_fdc_hide_active = snapshot_xml_read_uint(r, "fdc_hide_empty_active", &fdc_hide_active);

    /* Simulovaná verze firmware. Nastavujeme přímo (ne přes
     * unicard_set_fw, který má side effects disconnect+reconnect -
     * při loadu snapshotu chceme čistý state set bez UI dialogu). */
    const st_UNICARD_FW_DESC *fw = NULL;
    int fw_replaced = 0;       /* blok stavu patří jinému firmwaru */
    char *fw_id = NULL;
    if (!unicard_available()) {
        /* Stroj bez modulu firmwaru: karta zůstane odpojená a stav karty
         * ze snapshotu se zahodí (unicard_state_apply() s NULL). */
        if (g_unicard.connected == UNICARD_CONNECTION_CONNECTED)
            SNAP_WARN("unicard", "No Unicard firmware on this machine, the card from the snapshot stays disconnected");
        g_unicard.connected = UNICARD_CONNECTION_DISCONNECTED;
        fw_replaced = 1;
    } else if (snapshot_xml_read_string(r, "fw_id", &fw_id)) {
        fw = unicard_fw_find(fw_id);
        if (!fw) {
            SNAP_WARN("unicard", "Unknown firmware '%s' in snapshot, the machine default is used"
                      " and the card state from the snapshot is dropped", fw_id ? fw_id : "");
            fw = unicard_fw_default_for(g_mzarch_platform_numeric);
            fw_replaced = 1;
        }
        g_free(fw_id);
    } else if (snapshot_xml_read_uint(r, "fw_emulated", &uval)) {
        fw = unicard_fw_find_legacy((int)uval);
    }
    if (fw) {
        /* Sanity: firmware, který na stroji neexistuje (cross-mzarch load),
         * nahradí výchozí firmware stroje. */
        if (!fw->available_on(g_mzarch_platform_numeric)) {
            SNAP_WARN("unicard", "Firmware '%s' does not exist on this machine, the machine default is used"
                      " and the card state from the snapshot is dropped", fw->id);
            fw = unicard_fw_default_for(g_mzarch_platform_numeric);
            fw_replaced = 1;
        }
    }

    unsigned fw_state = 0;
    if (snapshot_xml_read_uint(r, "fw_state", &fw_state)) {
        /* Snapshot se stavem karty (E8): blok jen pro firmware, který ho zapsal. */
        uint8_t *blob = NULL;
        size_t blob_len = 0;
        if (fw_state && !fw_replaced
            && snapshot_io_entry_exists(ctx->io, "devices/unicard_fw.bin")
            && snapshot_io_read_bin(ctx->io, "devices/unicard_fw.bin", &blob, &blob_len) != SNAPSHOT_OK) {
            blob = NULL;
            blob_len = 0;
        }
        /* připojení z doby před načtením: zapíná-li snapshot kartu, dostane
         * prázdný Quick Disk karty obraz ze stavu (unicard_state_apply_ex()) */
        int ar = unicard_state_apply_ex(fw ? fw : g_unicard.fw, (en_UNICARD_CONNECTION)ini_connected,
                                        g_unicard.connected, blob, blob_len);
        if (ar < 0)
            SNAP_WARN("unicard", "Card state in the snapshot is not valid for firmware '%s',"
                      " the card starts as after power on", g_unicard.fw ? g_unicard.fw->id : "");
        else if (ar > 0)
            SNAP_WARN("unicard", "A file or directory open on the card is no longer on the SD card;"
                      " it stays closed");
        g_free(blob);
    } else if (fw) {
        g_unicard.fw = fw;
    }
    /* Skrývání prázdné mechaniky A: prvky ze snapshotu; starší snapshot
     * s firmwarem, který lež má, = 1 (dřívější verze skrývaly vždy) */
    {
        const st_UNICARD_FW_DESC *hfw = unicard_get_fw();
        const unsigned legacy = (hfw && hfw->fdc_hide_empty) ? 1u : (unsigned)g_unicard.fdc_hide_empty;
        const unsigned legacy_active = (hfw && hfw->fdc_hide_empty) ? 1u : (unsigned)g_unicard.fdc_hide_empty_active;
        g_unicard.fdc_hide_empty = (have_fdc_hide ? fdc_hide : legacy) ? 1 : 0;
        g_unicard.fdc_hide_empty_active = (have_fdc_hide_active ? fdc_hide_active : legacy_active) ? 1 : 0;
        snapshot_config_pin_ini_value("UNICARD", "fdc_hide_empty", ini_fdc_hide);
    }
    /* Verze FW jen pro běh - INI hodnota se připne. */
    snapshot_config_pin_ini_value("UNICARD", "fw_version", ini_fw);

    /* Pracovní adresář (CWD uvnitř SD karty - FatFS vlastnost, stav stroje).
     * Obnovujeme přes unicard_chdir(), který nastaví g_unicard.work_dir
     * s jail kontrolou a ověřením existence adresáře.
     *
     * POZOR: dříve se zde chybně volalo unicard_set_sd_root_dirpath(work_dir),
     * což uloženou hodnotu CWD nacpalo do KONFIGURACE SD root. SD root je ale
     * host konfigurace (CFGELM, INI) - kam uživatel namapoval SD kartu - NE
     * stav stroje. Snapshot ji nesmí přepisovat (jinak se po loadu rozbije
     * nastavení SD root a navíc se neobnoví CWD). */
    char *work_dir = NULL;
    if (snapshot_xml_read_string(r, "work_dir", &work_dir)) {
        if (work_dir && work_dir[0] != '\0') {
            unicard_chdir(work_dir);
        }
        g_free(work_dir);
    }

    snapshot_xml_leave_element(r); /* unicard_state */
    snapshot_xml_reader_free(r);

    return SNAPSHOT_OK;
}


void snap_unicard_register(void)
{
    snapshot_register_component("unicard",
                                SNAPSHOT_PRIORITY_DEVICE,
                                snap_unicard_save,
                                snap_unicard_load,
                                true);
}
