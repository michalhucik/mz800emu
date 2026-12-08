/**
 * @file unicard_request.c
 * @brief Zásahy GUI do Unicardu přes emu vlákno (kontrakt v unicard_request.h).
 *
 * Argumenty zásahu (st_DEVICE_REQ_ARGS): i[0] = hodnota volby, str =
 * cesta SD root nebo identifikátor firmwaru (registr unicard_fw.h).
 */

#include <stdlib.h>
#include <string.h>

#include "unicard.h"
#include "unicard_request.h"
#include "device_request.h"
#include "emulator/mzarch/mzarch_platform.h"


/**
 * @brief Výsledek zásahu podle odmítnutí kartou kvůli neuložitelným změnám (rc-save2 F3).
 *
 * Karta odmítla uvolnit médium, jehož změny nejde uložit
 * (unicard_take_refused_unsaved()): zásah se hlásí jako odmítnutý
 * a GUI nabídne dialog "... without saving" (device_request_refuse_unsaved());
 * zásah zařazený znovu se souhlasem změny zahodí a proběhne.
 * @param action MEDIA_UNSAVED_ACTION_DISCONNECT u odpojení karty,
 *               MEDIA_UNSAVED_ACTION_CHANGE u připojení, změny firmwaru
 *               a SD root (tlačítko dialogu).
 * @return 0 = zásah proběhl, -1 = odmítnut kvůli neuložitelným změnám.
 * @pre Emu vlákno uvnitř funkce zásahu, hned po volání funkce karty.
 */
static int unicard_request_unsaved_result(en_MEDIA_UNSAVED_ACTION action)
{
    if (!unicard_take_refused_unsaved()) return 0;
    device_request_refuse_unsaved(action);
    return -1;
}


/** @brief Zásah: připojení (i[0] 0/1); médium se změnami, které nejde uložit, ho odmítne. */
static int unicard_request_exec_set_connected(const st_DEVICE_REQ_ARGS *a)
{
    (void) unicard_take_refused_unsaved();   /* jen výsledek tohoto zásahu (revize R2) */
    unicard_set_connected(a->i[0] ? UNICARD_CONNECTION_CONNECTED : UNICARD_CONNECTION_DISCONNECTED);
    return unicard_request_unsaved_result(a->i[0] ? MEDIA_UNSAVED_ACTION_CHANGE : MEDIA_UNSAVED_ACTION_DISCONNECT);
}


uint32_t unicard_request_set_connected(int connected)
{
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = connected ? 1 : 0;
    return device_request_submit("unicard_set_connected", unicard_request_exec_set_connected, &a);
}


/** @brief Zásah: připojení bez kontroly runtime (odmítnutí kvůli neuloženým změnám jako u připojení). */
static int unicard_request_exec_connect_bypass(const st_DEVICE_REQ_ARGS *a)
{
    (void)a;
    (void) unicard_take_refused_unsaved();   /* jen výsledek tohoto zásahu (revize R2) */
    unicard_bypass_runtime_check_once();
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    return unicard_request_unsaved_result(MEDIA_UNSAVED_ACTION_CHANGE);
}


uint32_t unicard_request_connect_bypass_check(void)
{
    return device_request_submit("unicard_connect_bypass", unicard_request_exec_connect_bypass, NULL);
}


/** @brief Zásah: firmware (str identifikátor z registru); odmítnutí kvůli neuloženým změnám jako u připojení. */
static int unicard_request_exec_set_fw(const st_DEVICE_REQ_ARGS *a)
{
    (void) unicard_take_refused_unsaved();   /* jen výsledek tohoto zásahu (revize R2) */
    unicard_set_fw(unicard_fw_find(a->str));
    return unicard_request_unsaved_result(MEDIA_UNSAVED_ACTION_CHANGE);
}


uint32_t unicard_request_set_fw(const char *fw_id)
{
    if (unicard_fw_find(fw_id) == NULL) return 0;
    st_DEVICE_REQ_ARGS a;
    if (!device_request_args_set_str(&a, fw_id)) return 0;
    return device_request_submit("unicard_set_fw", unicard_request_exec_set_fw, &a);
}


/** @brief Zásah: jen čtení SD (i[0] 0/1). */
static int unicard_request_exec_set_readonly(const st_DEVICE_REQ_ARGS *a)
{
    unicard_set_readonly(a->i[0]);
    return 0;
}


uint32_t unicard_request_set_readonly(int readonly)
{
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = readonly ? 1 : 0;
    return device_request_submit("unicard_set_readonly", unicard_request_exec_set_readonly, &a);
}


/** @brief Zásah: spravovaný FDC (i[0] en_UNICARD_MANAGED_FDC). */
static int unicard_request_exec_set_managed_fdc(const st_DEVICE_REQ_ARGS *a)
{
    unicard_set_managed_fdc((en_UNICARD_MANAGED_FDC)a->i[0]);
    return 0;
}


uint32_t unicard_request_set_managed_fdc(int managed_fdc)
{
    if (managed_fdc != UNICARD_MANAGED_FDC_NONE && managed_fdc != UNICARD_MANAGED_FDC_FDC0 &&
        managed_fdc != UNICARD_MANAGED_FDC_FDC1) return 0;
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = managed_fdc;
    return device_request_submit("unicard_set_managed_fdc", unicard_request_exec_set_managed_fdc, &a);
}


/** @brief Zásah: kontrola runtime při připojení (i[0] 0/1). */
static int unicard_request_exec_set_runtime_check(const st_DEVICE_REQ_ARGS *a)
{
    unicard_set_runtime_check_on_connect(a->i[0]);
    return 0;
}


uint32_t unicard_request_set_runtime_check(int enabled)
{
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = enabled ? 1 : 0;
    return device_request_submit("unicard_set_runtime_check", unicard_request_exec_set_runtime_check, &a);
}


/** @brief Zásah: automatická výměna obrazu Quick Disku karty (i[0] 0/1). */
static int unicard_request_exec_set_qd_auto_change(const st_DEVICE_REQ_ARGS *a)
{
    unicard_set_qd_auto_change(a->i[0]);
    return 0;
}


uint32_t unicard_request_set_qd_auto_change(int enabled)
{
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = enabled ? 1 : 0;
    return device_request_submit("unicard_set_qd_auto_change", unicard_request_exec_set_qd_auto_change, &a);
}


/** @brief Zásah: skrývání prázdné mechaniky A před IPL (i[0] 0/1). */
static int unicard_request_exec_set_fdc_hide_empty(const st_DEVICE_REQ_ARGS *a)
{
    unicard_set_fdc_hide_empty(a->i[0]);
    return 0;
}


uint32_t unicard_request_set_fdc_hide_empty(int enabled)
{
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = enabled ? 1 : 0;
    return device_request_submit("unicard_set_fdc_hide_empty", unicard_request_exec_set_fdc_hide_empty, &a);
}


/** @brief Zásah: síťový kabel karty (i[0] 0/1). */
static int unicard_request_exec_set_net_cable(const st_DEVICE_REQ_ARGS *a)
{
    unicard_set_net_cable(a->i[0]);
    return 0;
}


uint32_t unicard_request_set_net_cable(int cable)
{
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = cable ? 1 : 0;
    /* za záznamu vstupů smí: modul vidí změnu jako fakt LINK, ten se zaznamená */
    return device_request_submit_while_recording("unicard_set_net_cable", unicard_request_exec_set_net_cable, &a);
}


/** @brief Index klíče pravidel sítě v i[0] zásahu unicard_request_set_net_rule(). */
static const char *const s_net_rule_keys[] = { "net_profile", "net_allow", "net_deny" };


/** @brief Zásah: klíč pravidel sítě (i[0] index v s_net_rule_keys, str hodnota). */
static int unicard_request_exec_set_net_rule(const st_DEVICE_REQ_ARGS *a)
{
    if (a->i[0] < 0 || a->i[0] >= (int) G_N_ELEMENTS(s_net_rule_keys)) return -1;
    return (unicard_set_net_rule(s_net_rule_keys[a->i[0]], a->str, NULL) == 0) ? 0 : -1;
}


uint32_t unicard_request_set_net_rule(const char *key, const char *value)
{
    int idx = -1;
    for (int i = 0; i < (int) G_N_ELEMENTS(s_net_rule_keys); i++) {
        if (key && strcmp(key, s_net_rule_keys[i]) == 0) idx = i;
    }
    if (idx < 0 || (value && strlen(value) >= DEVICE_REQUEST_STR_MAX)) return 0;
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, value ? value : "");
    a.i[0] = idx;
    return device_request_submit_while_recording("unicard_set_net_rule", unicard_request_exec_set_net_rule, &a);
}


/** @brief Zásah: SD root (str adresář); odmítnutí kvůli neuloženým změnám jako u připojení. */
static int unicard_request_exec_set_sd_root(const st_DEVICE_REQ_ARGS *a)
{
    (void) unicard_take_refused_unsaved();   /* jen výsledek tohoto zásahu (revize R2) */
    unicard_apply_sd_root(a->str);
    return unicard_request_unsaved_result(MEDIA_UNSAVED_ACTION_CHANGE);
}


uint32_t unicard_request_set_sd_root(const char *path)
{
    if (!path || !path[0]) return 0;
    st_DEVICE_REQ_ARGS a;
    if (!device_request_args_set_str(&a, path)) return 0; /* delší cestu neořezávat */
    return device_request_submit("unicard_set_sd_root", unicard_request_exec_set_sd_root, &a);
}


/** @brief Zásah: reinicializace runtime firmwaru (str identifikátor z registru). */
static int unicard_request_exec_reinit_fw(const st_DEVICE_REQ_ARGS *a)
{
    return (EXIT_SUCCESS == unicard_reinit_sd_for_fw(unicard_fw_find(a->str))) ? 0 : -1;
}


/** @brief Zásah: reinicializace runtime výchozího firmwaru stroje. */
static int unicard_request_exec_reinit_default(const st_DEVICE_REQ_ARGS *a)
{
    (void)a;
    return (EXIT_SUCCESS == unicard_reinit_sd_for_fw(unicard_fw_default_for(g_mzarch_platform_numeric))) ? 0 : -1;
}


/** @brief Zásah: reinicializace pro zvolený firmware a po úspěchu připojení (odmítnutí kvůli neuloženým změnám jako u připojení). */
static int unicard_request_exec_reinit_connect(const st_DEVICE_REQ_ARGS *a)
{
    (void)a;
    (void) unicard_take_refused_unsaved();   /* jen výsledek tohoto zásahu (revize R2) */
    if (EXIT_SUCCESS != unicard_reinit_sd_for_current_fw()) return -1;
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    return unicard_request_unsaved_result(MEDIA_UNSAVED_ACTION_CHANGE);
}


uint32_t unicard_request_reinit(const char *name)
{
    if (!name) return 0;
    if (strcmp(name, UNICARD_REQUEST_NAME_REINIT_DEFAULT) == 0)
        return device_request_submit(UNICARD_REQUEST_NAME_REINIT_DEFAULT, unicard_request_exec_reinit_default, NULL);
    if (strcmp(name, UNICARD_REQUEST_NAME_REINIT_CONNECT) == 0)
        return device_request_submit(UNICARD_REQUEST_NAME_REINIT_CONNECT, unicard_request_exec_reinit_connect, NULL);
    return 0;
}


uint32_t unicard_request_reinit_fw(const char *fw_id)
{
    if (unicard_fw_find(fw_id) == NULL) return 0;
    st_DEVICE_REQ_ARGS a;
    if (!device_request_args_set_str(&a, fw_id)) return 0;
    return device_request_submit(UNICARD_REQUEST_NAME_REINIT_FW, unicard_request_exec_reinit_fw, &a);
}
