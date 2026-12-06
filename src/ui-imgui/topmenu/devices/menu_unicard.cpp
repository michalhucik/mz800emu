/**
 * @file menu_unicard.cpp
 * @brief Menu HW & Devices > Unicard a dotazy Unicard (nesoulad runtime na SD, volba verze manageru).
 *
 * Volby jen zařazují zásahy do emu vlákna (unicard_request.h); výsledky
 * reinicializace hlásí imgui_unicard_device_request_result(). Texty
 * rozhraní jsou přeložitelné (_(), _L()); označení verzí firmware
 * a manageru (label a runtime_label popisovačů z registru unicard_fw.h)
 * se nepřekládají.
 *
 * Vlákna: jen UI vlákno.
 */
#include "ui-imgui/uikit/ui_scale.h"
#include "main.h"
#include <stdbool.h>
#include <stdint.h>
#include <glib.h>

#include "libs/imgui/imgui.h"
#include "ui-imgui/uikit/ui_widgets.h" /* ui_tooltip_show(): bubliny se zalamováním */
#include "ui-imgui/imgui_modal.h"

// Lokalizace
#include "i18n.h"

#include "ui-imgui/topmenu/topmenu.h"

#include "hw-generic/unicard/unicard.h"
#include "hw-generic/ramdisk/ramdisk.h" /* stav zápisu RAM disku karty (E25c K2); s mzarch_config.h */
#include "hw-generic/unicard/unicard_request.h"
#include "hw-generic/unicard/unicard_net_host.h"
#include "hw-generic/unicard/unicard_net_policy.h"
#include "device_request.h"
#include "ui-imgui/devices/device_request_ui.h"
#include "baseui/baseui_filechooser.h"
#include "emulator/mzarch/mzarch_platform.h"
#include "ui-imgui/message/message_window.h"

extern "C"
{
    void imgui_menu_unicard(void);
    void imgui_unicard_runtime_mismatch_dialog(void);
    void imgui_unicard_reinit_choice_dialog(void);
    void imgui_unicard_net_rules_dialog(void);
}


/* State pro pending Reinit-choice dialog (stroj s více firmwary). Nastaveno
 * v menu po kliknutí "Reinitialize Runtime"; UI dialog je otevřen
 * v dalším frame. */
static bool s_unicard_reinit_choice_pending = false;

/* Firmware poslední zařazené reinicializace z dialogu volby (pro hlášení
 * výsledku zásahu UNICARD_REQUEST_NAME_REINIT_FW). */
static const st_UNICARD_FW_DESC *s_unicard_reinit_fw = NULL;


/**
 * @brief Počet firmwarů z registru dostupných na emulovaném stroji.
 * @return Počet (0 a více).
 */
static int unicard_fw_count_on_platform(void)
{
    int n = 0;
    for (int i = 0; i < unicard_fw_count(); i++)
    {
        if (unicard_fw_get(i)->available_on(g_mzarch_platform_numeric)) n++;
    }
    return n;
}


/**
 * @brief Stabilní ID dotazu nesouladu runtime na SD (část za "###" se nepřekládá).
 *
 * Otevření (imgui_modal_open_when_free()) i BeginPopupModal() s přeloženým
 * titulkem dají totéž ID v každém jazyce.
 */
#define UNICARD_RT_MISMATCH_POPUP_ID "###unicard_rt_mismatch"

/**
 * @brief Stabilní ID dotazu volby verze manageru při ruční reinicializaci (část za "###" se nepřekládá).
 */
#define UNICARD_REINIT_CHOICE_POPUP_ID "###unicard_reinit_choice"


/**
 * @brief Popis stavu runtime na SD pro řádek "State on SD:" dotazu nesouladu.
 *
 * Pokrývá všechny stavy en_UNICARD_RUNTIME_CHECK, které mohou dotaz otevřít
 * (DETECTED, UNKNOWN, NO_DIR). Označení runtime (runtime_label popisovače,
 * např. "mgr V2.4 (uc1)") se nepřekládá, slovní popisy ano.
 *
 * @param detected Stav z g_unicard_runtime_mismatch_state.
 * @param fw Firmware nalezený kontrolou (g_unicard_runtime_mismatch_detected), smí být NULL.
 * @return Text v jazyce rozhraní; statický řetězec (nebo řetězec katalogu gettext), neuvolňuje se.
 */
static const char *unicard_runtime_label(int detected, const st_UNICARD_FW_DESC *fw)
{
    switch (detected)
    {
    case UNICARD_RUNTIME_CHECK_DETECTED: return fw ? fw->runtime_label : _("unknown");
    case UNICARD_RUNTIME_CHECK_UNKNOWN:  return _("incomplete / inconsistent");
    case UNICARD_RUNTIME_CHECK_NO_DIR:   return _("missing '{SD}/unicard/' subdir");
    default:                             return _("unknown");
    }
}


/**
 * @brief Oznámí výsledek reinicializace runtime Unicardu (zásah emu vlákna).
 *
 * @param res Výsledek zásahu (device_request_take_result()).
 * @return true = výsledek patří Unicardu a byl ohlášen; false = jiný zásah.
 * @note UI vlákno (imgui_device_request_results()).
 */
bool imgui_unicard_device_request_result(const st_DEVICE_REQ_RESULT *res)
{
    if (res->status != DEVICE_REQ_DONE) return false;
    const char *name = res->name;
    bool ok = (res->rc == 0);

    if (strcmp(name, UNICARD_REQUEST_NAME_REINIT_CONNECT) == 0)
    {
        if (!ok) imgui_message_create(MESSAGE_TYPE_ERROR, _("Failed to reinitialize SD runtime."));
        return true;
    }
    if (strcmp(name, UNICARD_REQUEST_NAME_REINIT_FW) == 0)
    {
        if (ok)
        {
            char msg[256];
            snprintf(msg, sizeof(msg), _("Unicard runtime reinstalled with %s."),
                     s_unicard_reinit_fw ? s_unicard_reinit_fw->runtime_label : "?");
            imgui_message_create(MESSAGE_TYPE_INFO, msg);
        }
        else
            imgui_message_create(MESSAGE_TYPE_WARNING, _("Unicard runtime reinitialization failed."));
        return true;
    }
    if (strcmp(name, UNICARD_REQUEST_NAME_REINIT_DEFAULT) == 0)
    {
        if (ok)
            imgui_message_create(MESSAGE_TYPE_INFO,
                                 _("Unicard runtime files in '{SD}/unicard/' have been reinitialized."));
        else
            imgui_message_create(MESSAGE_TYPE_WARNING, _("Unicard runtime reinitialization failed."));
        return true;
    }
    return false;
}


/**
 * @brief Stabilní ID dialogu vlastních pravidel sítě (část za "###" se nepřekládá).
 */
#define UNICARD_NET_RULES_POPUP_ID "###unicard_net_rules"

/** @brief Velikost bufferu jednoho seznamu pravidel v dialogu (jako text zásahu, DEVICE_REQUEST_STR_MAX). */
#define UNICARD_NET_RULES_BUF 1024

/** @brief 1 = otevřít dialog pravidel sítě v příštím snímku (menu Network > Advanced rules...). */
static bool s_unicard_net_rules_pending = false;
/** @brief 1 = dialog pravidel právě otevřený (buffery naplněné). */
static bool s_unicard_net_rules_open = false;
/** @brief Úprava `net_allow` v dialogu. */
static char s_unicard_net_allow_buf[UNICARD_NET_RULES_BUF];
/** @brief Úprava `net_deny` v dialogu. */
static char s_unicard_net_deny_buf[UNICARD_NET_RULES_BUF];
/** @brief `net_allow` při otevření dialogu (zápis jen při vědomé změně proti němu). */
static char s_unicard_net_allow_orig[UNICARD_NET_RULES_BUF];
/** @brief `net_deny` při otevření dialogu. */
static char s_unicard_net_deny_orig[UNICARD_NET_RULES_BUF];
/** @brief true = `net_allow` z INI je delší než pole dialogu: jen zobrazit, nikdy nepřepsat. */
static bool s_unicard_net_allow_long = false;
/** @brief true = `net_deny` z INI je delší než pole dialogu. */
static bool s_unicard_net_deny_long = false;


/**
 * @brief Profil sítě v menu: jméno v INI, popisek a bublina.
 *
 * Popisky jsou anglicky (N_ pro katalog, za běhu _()); ID položky menu
 * je jméno profilu (nemění se s jazykem).
 */
typedef struct st_UNICARD_NET_PROFILE_ITEM {
    en_UNICARD_NET_PROFILE profile; /**< Profil. */
    const char *label;              /**< Popisek (N_). */
    const char *tip;                /**< Bublina (N_). */
} st_UNICARD_NET_PROFILE_ITEM;

/** @brief Položky přepínače profilu v pořadí menu. */
static const st_UNICARD_NET_PROFILE_ITEM s_unicard_net_profiles[] = {
    { UNICARD_NET_PROFILE_INTERNET, N_("Internet (web ports)"),
      N_("Default. Public internet addresses on TCP ports 80 and 443. "
         "Local network, this computer and special address ranges are blocked.") },
    { UNICARD_NET_PROFILE_INTERNET_LAN, N_("Internet and local network"),
      N_("As Internet, plus private networks 10.0.0.0/8, 172.16.0.0/12 and 192.168.0.0/16, "
         "TCP ports 80 and 443.") },
    { UNICARD_NET_PROFILE_CUSTOM, N_("Custom rules only"),
      N_("Only the targets listed in the allowed rules.") },
    { UNICARD_NET_PROFILE_LOOPBACK, N_("This computer only"),
      N_("Only 127.0.0.0/8 (servers on this computer), all ports. Names are not "
         "looked up in DNS.") },
    { UNICARD_NET_PROFILE_ALL, N_("Everything"),
      N_("All addresses and ports except the fixed bans (multicast, documentation "
         "networks, cloud metadata services, the MCP port of the emulator) and the "
         "denied rules. Use only if you trust the program on the MZ.") },
    { UNICARD_NET_PROFILE_OFF, N_("Off"),
      N_("No connections and no DNS lookups. The cable state still decides what "
         "the firmware sees on the network port.") },
};


/**
 * @brief Popis důvodu zákazu pro uživatele (přeložený).
 * @param reason Důvod (unicard_net_policy.h).
 * @param ip Cíl (rozliší třídu adresy u zákazu profilem).
 * @return Přeložený statický text.
 */
static const char *unicard_net_reason_label(en_UNICARD_NET_POLICY reason, uint32_t ip)
{
    switch (reason)
    {
        case UNICARD_NET_POLICY_OFF: return _("network profile Off");
        case UNICARD_NET_POLICY_OFFLINE: return _("offline mode");
        case UNICARD_NET_POLICY_ADDR: return _("not a unicast address");
        case UNICARD_NET_POLICY_DOCUMENTATION: return _("documentation network");
        case UNICARD_NET_POLICY_METADATA: return _("cloud metadata service");
        case UNICARD_NET_POLICY_PORT: return _("port reserved for the emulator");
        case UNICARD_NET_POLICY_DENY: return _("denied rule");
        case UNICARD_NET_POLICY_PROFILE_ADDR:
            switch (unicard_net_addr_class(ip))
            {
                case UNICARD_NET_ADDR_LOOPBACK: return _("this computer, not allowed by the profile");
                case UNICARD_NET_ADDR_PRIVATE: return _("local network, not allowed by the profile");
                default: return _("address not allowed by the profile");
            }
        case UNICARD_NET_POLICY_PROFILE_PORT: return _("port not allowed by the profile");
        case UNICARD_NET_POLICY_RATE: return _("too many attempts");
        case UNICARD_NET_POLICY_DNS_NAME: return _("local name, not looked up");
        case UNICARD_NET_POLICY_DNS_PROFILE: return _("the profile does not look up names");
        case UNICARD_NET_POLICY_NO_CABLE: return _("cable unplugged");
        default: return "";
    }
}


/**
 * @brief Podmenu Unicard > Network: kabel, profil, vlastní pravidla, poslední zákaz.
 *
 * Volby jen zařazují zásahy (unicard_request_set_net_cable(),
 * unicard_request_set_net_rule()); za přehrávání vstupů je emu vlákno
 * odmítne. Program na MZ pravidla měnit nemůže.
 * @param net_avail Firmware má síťový port (jinak je podmenu zašedlé).
 * @pre UI vlákno, volající drží zámek stavu zařízení.
 */
static void unicard_menu_network(bool net_avail)
{
    bool open = ImGui::BeginMenu(_L("Network###unicard_network"), net_avail);
    if (!open)
    {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        {
            ui_tooltip_show(net_avail
                ? _("Network cable and the rules for the connections of the card.")
                : _("The selected firmware has no network port."));
        }
        return;
    }

    /* Síťový kabel karty (E7b): za přehrání vstupů se zásah odmítne, za
     * záznamu provede (fakt LINK jde do záznamu). */
    bool net_cable = unicard_get_net_cable() ? true : false;
    if (ImGui::MenuItem(_L("Network cable connected###unicard_net_cable"), NULL, net_cable))
    {
        unicard_request_set_net_cable(net_cable ? 0 : 1);
    };
    if (ImGui::IsItemHovered())
    {
        ui_tooltip_show(
            _("The card's network port is connected to the network of this computer: "
              "a program on the MZ can connect to servers allowed by the profile below. "
              "With firmware 0.37 the card itself also contacts the MZPico cloud server "
              "every minute. Off: the card has no network."));
    };

    ImGui::Separator();
    ImGui::TextDisabled("%s", _("Allowed connections"));
    const char *cur = unicard_get_net_rule("net_profile");
    en_UNICARD_NET_PROFILE cur_p = UNICARD_NET_PROFILE_COUNT;
    if (cur) (void) unicard_net_profile_parse(cur, &cur_p);
    for (size_t i = 0; i < G_N_ELEMENTS(s_unicard_net_profiles); i++)
    {
        const st_UNICARD_NET_PROFILE_ITEM *it = &s_unicard_net_profiles[i];
        const char *name = unicard_net_profile_name(it->profile);
        char label[160];
        snprintf(label, sizeof(label), "%s###unicard_net_profile_%s", _(it->label), name);
        if (ImGui::MenuItem(label, NULL, cur_p == it->profile) && cur_p != it->profile)
        {
            unicard_request_set_net_rule("net_profile", name);
        };
        if (ImGui::IsItemHovered()) ui_tooltip_show(_(it->tip));
    }

    ImGui::Separator();
    if (ImGui::MenuItem(_L("Advanced rules...###unicard_net_rules_open")))
    {
        s_unicard_net_rules_pending = true;
    };
    if (ImGui::IsItemHovered())
    {
        ui_tooltip_show(_("Extra allowed and denied targets in addition to the profile. "
                          "Denied rules win over everything."));
    };

    const char *rules_err = unicard_get_net_rules_error();
    if (rules_err)
    {
        ImGui::Separator();
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f), "%s", _("Invalid rules, the network is off:"));
        ImGui::TextUnformatted(rules_err);
    }

    st_UNICARD_NET_BLOCKED b;
    unicard_net_host_get_last_blocked(&b);
    if (b.valid)
    {
        ImGui::Separator();
        char target[64];
        if (b.ip)
            snprintf(target, sizeof(target), "%u.%u.%u.%u:%u", b.ip >> 24, (b.ip >> 16) & 0xFF,
                     (b.ip >> 8) & 0xFF, b.ip & 0xFF, b.port);
        else
            snprintf(target, sizeof(target), "%s", _("name lookup"));
        ImGui::TextDisabled("%s %s (%s)", _("Last blocked:"), target, unicard_net_reason_label(b.reason, b.ip));
        if (ImGui::IsItemHovered())
        {
            char tip[160];
            snprintf(tip, sizeof(tip), _("Blocked attempts since start: %u"), (unsigned) b.count);
            ui_tooltip_show(tip);
        }
    }
    ImGui::EndMenu();
}


/**
 * @brief Jeden řádek úpravy seznamu pravidel s kontrolou syntaxe.
 *
 * Seznam delší než pole dialogu (UNICARD_NET_RULES_BUF - 1 bajtů; INI ho
 * mít může, MCP ho nastaví) se jen ukáže jako neaktivní s poznámkou
 * a dialog ho nepřepíše (zkrácený text by pravidla ztratil).
 * @param label Popisek (přeložený).
 * @param id Stabilní ID pole ("##...").
 * @param key Klíč INI (`net_allow`, `net_deny`).
 * @param buf Buffer (UNICARD_NET_RULES_BUF).
 * @param too_long true = seznam se do pole nevejde (jen zobrazit).
 * @return true = obsah platný (u dlouhého seznamu vždy: nemění se).
 */
static bool unicard_net_rules_field(const char *label, const char *id, const char *key, char *buf, bool too_long)
{
    ImGui::TextUnformatted(label);
    if (too_long)
    {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ui_px2(420, 0).x);
        ImGui::TextDisabled("%s", _("The list is too long to edit here and stays unchanged; "
                                    "edit it in the INI file or over MCP."));
        ImGui::PopTextWrapPos();
        return true;
    }
    ImGui::SetNextItemWidth(ui_px2(420, 0).x);
    ImGui::InputText(id, buf, UNICARD_NET_RULES_BUF);
    char *err = NULL;
    bool ok = unicard_net_policy_check_key(key, buf, &err) == 0;
    if (!ok)
    {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ui_px2(420, 0).x);
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f), "%s", err ? err : "");
        ImGui::PopTextWrapPos();
    }
    g_free(err);
    return ok;
}


/**
 * @brief Modální dialog vlastních pravidel sítě (`net_allow`, `net_deny`).
 *
 * Kontrola syntaxe při psaní (unicard_net_policy_check_key()); OK je jen
 * pro platná pravidla a zařadí zásah unicard_request_set_net_rule() jen
 * pro seznam, který uživatel v dialogu změnil (proti stavu při otevření,
 * bez mezer na okrajích). Seznam delší než pole dialogu se jen ukáže
 * a nikdy se nepřepíše. Volá se každý snímek z main_window pod zámkem stavu
 * zařízení.
 * @pre UI vlákno, volající drží zámek stavu zařízení.
 */
void imgui_unicard_net_rules_dialog(void)
{
    if (!s_unicard_net_rules_pending) return;
    if (!s_unicard_net_rules_open)
    {
        const char *a = unicard_get_net_rule("net_allow");
        const char *d = unicard_get_net_rule("net_deny");
        s_unicard_net_allow_long = strlen(a ? a : "") >= sizeof(s_unicard_net_allow_buf);
        s_unicard_net_deny_long = strlen(d ? d : "") >= sizeof(s_unicard_net_deny_buf);
        g_strlcpy(s_unicard_net_allow_buf, a ? a : "", sizeof(s_unicard_net_allow_buf));
        g_strlcpy(s_unicard_net_deny_buf, d ? d : "", sizeof(s_unicard_net_deny_buf));
        g_strlcpy(s_unicard_net_allow_orig, s_unicard_net_allow_buf, sizeof(s_unicard_net_allow_orig));
        g_strlcpy(s_unicard_net_deny_orig, s_unicard_net_deny_buf, sizeof(s_unicard_net_deny_orig));
        g_strstrip(s_unicard_net_allow_orig);
        g_strstrip(s_unicard_net_deny_orig);
        s_unicard_net_rules_open = true;
    }

    /* jen při volnu: jinak by OpenPopup() zavřel jiný otevřený modál (imgui_modal.h) */
    imgui_modal_open_when_free(UNICARD_NET_RULES_POPUP_ID);

    char title[160];
    snprintf(title, sizeof(title), "%s%s", _("Unicard network rules"), UNICARD_NET_RULES_POPUP_ID);
    if (ImGui::BeginPopupModal(title, NULL, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ui_px2(420, 0).x);
        ImGui::TextWrapped("%s",
            _("Items are separated by commas: target:port. Target is an IPv4 address, "
              "a network such as 192.168.1.0/24, or 'public' (public internet addresses). "
              "Port is a number, a range such as 6500-6510, or *. Names are not allowed. "
              "Example: 192.168.1.50:6502, public:23"));
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        bool ok_allow = unicard_net_rules_field(_("Allowed in addition to the profile:"), "##unicard_net_allow",
                                                "net_allow", s_unicard_net_allow_buf, s_unicard_net_allow_long);
        ImGui::Spacing();
        bool ok_deny = unicard_net_rules_field(_("Denied (wins over everything):"), "##unicard_net_deny",
                                               "net_deny", s_unicard_net_deny_buf, s_unicard_net_deny_long);
        ImGui::Spacing();
        ImGui::TextDisabled("%s", _("Fixed bans that no rule opens: 0.0.0.0/8, multicast, 240.0.0.0/4, "
                                    "documentation networks, cloud metadata services, port 0 and the MCP port."));
        ImGui::Separator();

        bool close = false;
        ImGui::BeginDisabled(!(ok_allow && ok_deny));
        if (ImGui::Button(_L("OK##unicard_net_rules_ok"), ui_px2(69, 0)))
        {
            /* jen vědomá změna v dialogu; dlouhý seznam nikdy (zkrácený text) */
            if (!s_unicard_net_allow_long
                && strcmp(s_unicard_net_allow_orig, g_strstrip(s_unicard_net_allow_buf)) != 0)
                unicard_request_set_net_rule("net_allow", s_unicard_net_allow_buf);
            if (!s_unicard_net_deny_long
                && strcmp(s_unicard_net_deny_orig, g_strstrip(s_unicard_net_deny_buf)) != 0)
                unicard_request_set_net_rule("net_deny", s_unicard_net_deny_buf);
            close = true;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(_L("Cancel##unicard_net_rules_cancel"), ui_px2(69, 0))) close = true;
        if (close)
        {
            s_unicard_net_rules_pending = false;
            s_unicard_net_rules_open = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}


/**
 * @brief Modální dialog nesouladu runtime na SD s volbou firmware.
 *
 * Nabídne Reinitialize, Continue a Cancel. Volá se každý snímek
 * z main_window pod zámkem stavu zařízení, otevře se při nenulovém
 * `g_unicard_runtime_mismatch_pending` (nastaví ho unicard_set_connected()
 * v emu vlákně). Volby jen zařadí zásah (unicard_request.h) a dialog
 * zavřou; neúspěšnou reinicializaci ohlásí
 * imgui_unicard_device_request_result(), Unicard pak zůstane odpojený.
 *
 * @pre UI vlákno, volající drží zámek stavu zařízení.
 */
void imgui_unicard_runtime_mismatch_dialog(void)
{
    if (g_unicard_runtime_mismatch_pending == 0) return;

    /* Otevre popup pri prvnim frame s pending flagem. */
    /* jen při volnu: jinak by OpenPopup() zavřel jiný otevřený modál (imgui_modal.h);
     * ID nezávislé na překladu titulku ("###") */
    imgui_modal_open_when_free(UNICARD_RT_MISMATCH_POPUP_ID);

    char title[160];
    snprintf(title, sizeof(title), "%s%s", _("Unicard runtime mismatch"), UNICARD_RT_MISMATCH_POPUP_ID);
    ImGui::SetNextWindowSize(ui_px2(274, 0), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal(title, NULL, ImGuiWindowFlags_AlwaysAutoResize))
    {
        const char *detected = unicard_runtime_label(g_unicard_runtime_mismatch_state,
                                                     g_unicard_runtime_mismatch_detected);
        const char *selected = unicard_get_fw() ? unicard_get_fw()->label : "?";

        ImGui::TextWrapped("%s",
            _("SD card runtime in '{SD}/unicard/' is missing, incomplete, "
              "or does not match the selected firmware."));
        ImGui::Spacing();
        ImGui::Text("%s %s", _("State on SD:"), detected);
        ImGui::Text("%s %s", _("Selected firmware:"), selected);
        ImGui::Spacing();
        ImGui::TextWrapped("%s",
            _("[Reinitialize] overwrites the SD manager files to match the "
              "selected firmware. [Continue] connects with the mismatch "
              "(client may see inconsistent behavior). [Cancel] leaves "
              "the Unicard disconnected."));
        ImGui::Separator();

        if (ImGui::Button(_L("Reinitialize##unicard_rt_reinit"), ui_px2(69, 0)))
        {
            /* Smaze stary MGR + nainstaluje aktualni FW manager + cfg,
             * po uspechu pripoji (emu vlakno). Selhani ohlasi okno zprav,
             * Unicard pak zustane odpojeny. */
            g_unicard_runtime_mismatch_pending = 0;
            ImGui::CloseCurrentPopup();
            unicard_request_reinit(UNICARD_REQUEST_NAME_REINIT_CONNECT);
        }
        ImGui::SameLine();
        if (ImGui::Button(_L("Continue##unicard_rt_continue"), ui_px2(69, 0)))
        {
            g_unicard_runtime_mismatch_pending = 0;
            ImGui::CloseCurrentPopup();
            /* Pripojit s zachovanim stareho runtime (mismatch). Klient
             * uvidi staré MGR ale dispatch běží podle nové FW volby.
             * One-shot bypass aby se znovu neotevřel mismatch dialog. */
            unicard_request_connect_bypass_check();
        }
        ImGui::SameLine();
        if (ImGui::Button(_L("Cancel##unicard_rt_cancel"), ui_px2(69, 0)))
        {
            g_unicard_runtime_mismatch_pending = 0;
            ImGui::CloseCurrentPopup();
            /* Necháme Unicard disconnected. */
        }
        ImGui::EndPopup();
    }
}


/**
 * @brief Modální dialog volby verze manageru při ruční reinicializaci (stroj s více firmwary).
 *
 * Nabídne runtime každého firmwaru dostupného na stroji (runtime_label
 * z registru); volba nezávisí na zvoleném firmware (pro testování jde
 * nainstalovat i jinou verzi). Volá se každý
 * snímek z main_window pod zámkem stavu zařízení. Reinicializaci provede
 * emu vlákno, výsledek ohlásí imgui_unicard_device_request_result().
 *
 * @pre UI vlákno, volající drží zámek stavu zařízení.
 */
void imgui_unicard_reinit_choice_dialog(void)
{
    if (!s_unicard_reinit_choice_pending) return;

    /* jen při volnu: jinak by OpenPopup() zavřel jiný otevřený modál (imgui_modal.h);
     * ID nezávislé na překladu titulku ("###") */
    imgui_modal_open_when_free(UNICARD_REINIT_CHOICE_POPUP_ID);

    char title[160];
    snprintf(title, sizeof(title), "%s%s", _("Reinitialize Unicard runtime"), UNICARD_REINIT_CHOICE_POPUP_ID);
    if (ImGui::BeginPopupModal(title, NULL, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextWrapped("%s",
            _("Choose which manager version to install in '{SD}/unicard/'. "
              "This will overwrite the existing manager files."));
        ImGui::Spacing();
        ImGui::TextWrapped("%s",
            _("Note: This choice is independent of the currently selected "
              "simulated firmware. You can install one version while "
              "simulating the other (useful for testing)."));
        ImGui::Separator();

        /* Auto-sized buttons (ImVec2(0,0)) - ImGui spočítá šířku dle
         * textu + padding. Pevná šířka 160 px useknula label
         * "mgr V2.11b (uc3)". Dialog se přizpůsobí (AlwaysAutoResize).
         * Popisky jsou jména verzí (nepřekládají se), ID podle identifikátoru. */
        for (int i = 0; i < unicard_fw_count(); i++)
        {
            const st_UNICARD_FW_DESC *fw = unicard_fw_get(i);
            if (!fw->available_on(g_mzarch_platform_numeric)) continue;
            char label[96];
            snprintf(label, sizeof(label), "%s##unicard_reinit_%s", fw->runtime_label, fw->id);
            if (ImGui::Button(label))
            {
                s_unicard_reinit_choice_pending = false;
                ImGui::CloseCurrentPopup();
                s_unicard_reinit_fw = fw;
                unicard_request_reinit_fw(fw->id);
            }
            ImGui::SameLine();
        }
        if (ImGui::Button(_L("Cancel##unicard_reinit_cancel")))
        {
            s_unicard_reinit_choice_pending = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}


/**
 * @brief Řádek menu Unicard o RAM disku karty a druhém zapisovateli jeho souboru (E25c K2).
 *
 * Odmítnutý obraz (unicard_ramdisk_refused_path()): karta RAM disk ze SD
 * nepřipojila, protože do souboru už zapisuje jiné médium. Overlay, který
 * ustoupil Quick Disku nebo FDD (RAMDISK_FILE_SHARED): změny zůstávají jen
 * v paměti, dokud karta obraz znovu nepřipojí. Jinak nic nenakreslí.
 * @pre UI vlákno uvnitř otevřeného menu ImGui, pod device_state_lock().
 */
static void imgui_menu_unicard_ramdisk_state(void)
{
#if CFG_HWEXT_HAVE_RAMDISK
    if (!UNICARD_TEST_IS_CONNECTED)
        return;
    const char *refused = unicard_ramdisk_refused_path();
    if (refused)
    {
        ImGui::TextDisabled("%s", _("RAM disk image not attached (another medium writes to the file)"));
        ui_tooltipf(_("Another medium (MZ-1R18, a Pezik, a Quick Disk or a floppy drive) already writes to the RAM disk image %s, so the card did not attach it."), refused);
        return;
    }
    char *path = NULL;
    if (ramdisk_writer_file_state(RAMDISK_WRITER_EXT, &path) == RAMDISK_FILE_SHARED)
    {
        ImGui::TextDisabled("%s", _("RAM disk changes kept in memory only (another medium writes to the image)"));
        ui_tooltipf(_("A Quick Disk or a floppy drive writes to the RAM disk image %s. The card keeps the changes of its RAM disk in memory only until it attaches the image again."), path ? path : "");
    }
    g_free(path);
#endif
}


/**
 * @brief Menu HW & Devices > Unicard: připojení, firmware, SD, Read-only SD, síť, spravovaný FDC.
 *
 * Volby jen zařadí zásah (unicard_request.h), provede je emu vlákno. Bez
 * modulu firmwaru pro stroj (unicard_available() = 0) je menu neaktivní.
 * @pre UI vlákno, volající drží zámek stavu zařízení.
 */
void imgui_menu_unicard(void)
{
    /* bez modulu firmwaru pro stroj (unicard_available()) je menu neaktivní */
    if (ImGui::BeginMenu(_L("Unicard"), unicard_available() ? true : false))
    {
        /* Label se mění podle stavu (= užitečnější než pevný "Connected"
         * s checkboxem - user okamžitě vidí v menu zda je připojeno). */
        const char *conn_label = UNICARD_TEST_IS_CONNECTED
                                  ? _L("Unicard Connected")
                                  : _L("Unicard Not Connected");
        if (ImGui::MenuItem(conn_label, NULL, UNICARD_TEST_IS_CONNECTED))
        {
            unicard_request_set_connected(UNICARD_TEST_IS_CONNECTED ? 0 : 1);
        };

        /* RAM disk karty a druhý zapisovatel jeho souboru (E25b): odmítnutý
         * obraz i overlay, který ustoupil Quick Disku nebo FDD, nesmí být
         * tiché (E25c K2) */
        imgui_menu_unicard_ramdisk_state();

        ImGui::Separator();

        /* Radio simulované verze firmwaru: firmwary z registru dostupné na
         * stroji (unicard_fw.h). Stroj s jediným firmwarem radio nemá
         * (radio s 1 položkou nedává smysl).
         *
         * Při změně FW se vynutí disconnect+reconnect (viz unicard_set_fw),
         * protože chování repozitáře závisí na firmwaru. */
        if (unicard_fw_count_on_platform() > 1)
        {
            const st_UNICARD_FW_DESC *current_fw = unicard_get_fw();
            for (int i = 0; i < unicard_fw_count(); i++)
            {
                const st_UNICARD_FW_DESC *fw = unicard_fw_get(i);
                if (!fw->available_on(g_mzarch_platform_numeric)) continue;
                bool is_current = (fw == current_fw);
                /* Jméno verze se nepřekládá; stabilní ID přes ###id. */
                char fw_label[96];
                snprintf(fw_label, sizeof(fw_label), _("Firmware: %s"), fw->label);
                char fw_item[128];
                snprintf(fw_item, sizeof(fw_item), "%s###unicard_fw_%s", fw_label, fw->id);
                if (ImGui::MenuItem(fw_item, NULL, is_current))
                {
                    if (!is_current) unicard_request_set_fw(fw->id);
                };
            }
        }

        bool runtime_check = unicard_get_runtime_check_on_connect() ? true : false;
        if (ImGui::MenuItem(_L("Check runtime version on connect"), NULL, runtime_check))
        {
            unicard_request_set_runtime_check(runtime_check ? 0 : 1);
        };
        if (ImGui::IsItemHovered())
        {
            ui_tooltip_show(
                _("On Connect, verify that {SD}/unicard/ contains the manager "
                  "matching the selected firmware. Mismatch shows a dialog "
                  "with option to reinitialize."));
        };

        /* R/O režim SD karty (Read-only SD) - chrání soubory na SD:
         * zápisové operace Unicard API selžou, jednotky karty zapisují jen
         * do paměti (unicard_set_readonly()). Volitelné per uživatel,
         * persistentní v ini souboru. Lze togglovat za běhu i bez
         * disconnect/connect. */
        bool ro = unicard_test_readonly() ? true : false;
        if (ImGui::MenuItem(_L("Read-only SD"), NULL, ro))
        {
            unicard_request_set_readonly(ro ? 0 : 1);
        };

        /* Automatická výměna obrazu Quick Disku karty (E9d): jen obraz
         * karty (qd.cfg / MOUNT 5), ne zavaděč ani obraz uživatele. Mění
         * chování stroje: za záznamu a přehrání vstupů se zásah odmítne. */
        bool qd_auto_change = unicard_get_qd_auto_change() ? true : false;
        if (ImGui::MenuItem(_L("Auto-change Quick Disk side"), NULL, qd_auto_change))
        {
            unicard_request_set_qd_auto_change(qd_auto_change ? 0 : 1);
        };
        if (ImGui::IsItemHovered())
        {
            ui_tooltip_show(
                _("As the card does: when the motor of the card's Quick Disk stops, "
                  "the card opens the next side of the image after QD_CHANGE seconds "
                  "(unicard.cfg, default 3): name_A.mzq -> name_B.mzq, "
                  "name-1.mzq -> name-2.mzq. Off: the image stays."));
        };

        /* Skrývání prázdné mechaniky A před IPL (karta 0.37): jen firmware,
         * který to dělá (popisovač fdc_hide_empty), jinak zašedlé. Výchozí
         * vypnuto - řadič FDC je zařízení emulátoru. Zavádění kartou volí
         * ROM Disk > Unicard (menu_romdisk.cpp, plán R1). Uplatní se při
         * příštím resetu MZ; za záznamu a přehrání vstupů se zásah odmítne. */
        const st_UNICARD_FW_DESC *hide_fw = unicard_get_fw();
        bool hide_avail = (hide_fw && hide_fw->fdc_hide_empty) ? true : false;
        bool fdc_hide = unicard_get_fdc_hide_empty() ? true : false;
        if (ImGui::MenuItem(_L("Hide empty floppy drive A from IPL###unicard_fdc_hide_empty"), NULL, fdc_hide, hide_avail))
        {
            unicard_request_set_fdc_hide_empty(fdc_hide ? 0 : 1);
        };
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        {
            ui_tooltip_show(
                _("As the card with firmware 0.37 does: when drive A of the managed floppy "
                  "controller is empty (or unicard/fd0disabled.cfg is on the SD card), the "
                  "IPL does not see the controller and goes on to the ROM disk. Off (default): "
                  "the card leaves the floppy controller alone and the IPL shows Floppy. "
                  "Applies at the next reset."));
        };

        /* Síť karty (E7b, E17): jen u firmwaru se sítí (popisovač
         * network_port), jinak podmenu zašedlé. Stabilní ID ###, aby se
         * položky nezměnily s jazykem. */
        const st_UNICARD_FW_DESC *net_fw = unicard_get_fw();
        bool net_avail = (net_fw && net_fw->network_port) ? true : false;
        unicard_menu_network(net_avail);

        ImGui::Separator();

        /* Managed FDC: který FDC řadič Unicard API spravuje (mount DSK do
         * FDC). none = Unicard FDD příkazy se nepropagují. Změna ovlivní
         * jen budoucí operace - aktuální mounty zůstávají. */
        en_UNICARD_MANAGED_FDC managed_fdc = unicard_get_managed_fdc();
        bool managed_fdc_menu_open = ImGui::BeginMenu(_L("Managed FDC"));
        if (ImGui::IsItemHovered())
        {
            ui_tooltip_show(
                _("Which FDC controller the Unicard API manages (DSK mount).\n"
                  "'None' disables Unicard FDD commands.\n"
                  "Change affects only future operations."));
        };
        if (managed_fdc_menu_open)
        {
            if (ImGui::MenuItem(_L("None"), NULL, managed_fdc == UNICARD_MANAGED_FDC_NONE))
            {
                unicard_request_set_managed_fdc(UNICARD_MANAGED_FDC_NONE);
            };
            if (ImGui::MenuItem(_L("FDC0 (standard)"), NULL, managed_fdc == UNICARD_MANAGED_FDC_FDC0))
            {
                unicard_request_set_managed_fdc(UNICARD_MANAGED_FDC_FDC0);
            };
            if (ImGui::MenuItem(_L("FDC1 (secondary)"), NULL, managed_fdc == UNICARD_MANAGED_FDC_FDC1))
            {
                unicard_request_set_managed_fdc(UNICARD_MANAGED_FDC_FDC1);
            };
            ImGui::EndMenu();
        };

        ImGui::Separator();

        /* Změnu SD root adresáře lze provést za běhu i při připojené
         * Unicard - callback (unicard_ui_select_sd_root_directory_cb)
         * provede on-the-fly force disconnect + reconnect na nový root.
         * Dříve byla položka enabled jen v disconnected stavu. */
        if (ImGui::MenuItem(_L("Set SD Root Directory..."), NULL, false, true))
        {
            unicard_ui_select_sd_root_directory();
        };
        if (ImGui::IsItemHovered())
        {
            ui_tooltip_show(
                _("Change the host directory used as the Unicard SD root.\n"
                  "If connected, the Unicard is automatically reconnected "
                  "to the new root."));
        };

        /* Manuální reinicializace runtime souborů v {SD}/unicard/.
         * Stroj s více firmwary: dialog s volbou runtime (= volba je
         * nezávislá na FW radio, user může explicitně chtít jinou verzi
         * pro testovací scénáře). Stroj s jediným firmwarem: bez dialogu,
         * runtime výchozího firmwaru stroje.
         *
         * Enabled vždy pokud máme platný SD root path - reinit nepotřebuje
         * aktivní Connect (volá unicard_reinit_sd_for_fw která pracuje
         * přímo s INI sd_root). Naopak je užitečná i pokud user zrušil
         * Connect po mismatch dialogu a chce SD přepsat před dalším
         * pokusem. */
        char *sd_root_now = unicard_get_sd_root_dirpath();
        bool reinit_enabled = (sd_root_now != NULL && sd_root_now[0] != '\0');
        if (ImGui::MenuItem(_L("Reinitialize Runtime..."), NULL, false, reinit_enabled))
        {
            if (unicard_fw_count_on_platform() > 1)
            {
                /* Dialog s volbou runtime / Cancel */
                s_unicard_reinit_choice_pending = true;
            }
            else
            {
                /* Jediný firmware: provedeme rovnou s overwrite (emu vlákno). */
                unicard_request_reinit(UNICARD_REQUEST_NAME_REINIT_DEFAULT);
            }
        };
        if (ImGui::IsItemHovered())
        {
            ui_tooltip_show(
                _("Overwrites manager files in '{SD}/unicard/' (mgr.mzf, "
                  "mgr800.mzf, mgr700.mzf, mgr1500.mzf) with the selected "
                  "version.\nOn MZ-800 prompts for mgr V2.4 vs V2.11b."));
        };

        ImGui::EndMenu();
    };
}
