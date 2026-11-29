/**
 * @file   ui_fonts.h
 * @brief  Písma UI: naplnění atlasu ImGui písmy Inter, JetBrains Mono a Lucide pro všechna okna i overlay menu.
 *
 * Okna aplikace a overlay menu kreslí týmiž písmy (tytéž objekty ImFont,
 * každý soubor písma je v atlasu jednou):
 *
 * | Písmo | Zdroje v pořadí přednosti | Kdo ho vrací |
 * |---|---|---|
 * | základní (první v atlasu) | Inter-Regular, NotoSansJP, ikony výběru souborů (IGFD), mzglyphs, DroidSans | výchozí písmo ImGui, overlay_font_ui() |
 * | tučnější | Inter-SemiBold, NotoSansJP | ui_font_bold(), overlay_font_ui_bold() |
 * | neproporcionální | JetBrainsMono-Regular, NotoSansJP, mzglyphs | ui_font_mono(), overlay_font_mono() |
 * | ikony | lucide (jen soukromá oblast Unicode) | ui_font_icons(), overlay_font_icons() |
 *
 * U znaku, který má víc zdrojů, platí první zdroj v pořadí. DroidSans je
 * proto jen záloha pro znaky, které dřívější zdroje nemají: z rozsahů
 * U+0020 až U+024F a U+0400 až U+04FF chybí v dodávané verzi Inter jen
 * U+00AD, U+0149, U+01C4, U+047A až U+047F a U+049E až U+049F a DroidSans
 * z nich má všechny kromě U+01C4 (změřeno z tabulek cmap obou souborů).
 * Atlas ImGui s dynamickými texturami bere glyfy ze zdroje bez ohledu na
 * ImFontConfig::GlyphRanges; omezuje je jen GlyphExcludeRanges. Z písem
 * Inter a JetBrains Mono se neberou glyfy soukromé oblasti Unicode: na
 * U+E000 a U+E100 až U+E4FF jsou znaky Sharp z mzglyphs.ttf, na U+F001 až
 * U+F26C ikony výběru souborů. Ikony Lucide (U+E038 až U+E765) se s mzglyphs
 * překrývají, proto jsou samostatné písmo a kreslí se jen jím.
 *
 * Písma se přidávají s referenční velikostí UI_FONT_BASE (logické pixely);
 * skutečnou velikost určuje styl ImGui (ui_scale_apply_to_imgui()). ImGui
 * bere velikost písma jako výšku řádku (ascent - descent): řádek má při
 * stejné velikosti u všech písem stejnou výšku, velikost em se liší
 * (Inter 1/1,21 a JetBrains Mono 1/1,32 výšky řádku).
 *
 * Písma načítá overlay_style_load_fonts() (ui-imgui/overlay/overlay_style.h);
 * tento modul k nim přidává zdroje, které potřebují okna, a náhradu při
 * chybějících souborech.
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef UI_FONTS_H
#define UI_FONTS_H

#include "libs/imgui/imgui.h"

#include "ui-imgui/uikit/ui_scale.h"

/**
 * @brief Poměr velikosti glyfů mzglyphs.ttf k písmu, do kterého se slučují.
 *
 * Glyfy se dřív načítaly ve 20 px do písma 28 px; poměr zůstává.
 */
#define UI_FONTS_MZGLYPHS_RATIO (20.0f / 28.0f)

/** @brief Jméno souboru základního písma UI v podadresáři `fonts` (pro chybovou hlášku volajícího). */
#define UI_FONTS_BASE_FILE "Inter-Regular.ttf"

/**
 * @brief Naplní prázdný atlas písmy UI (viz tabulka v popisu souboru).
 *
 * Soubory hledá v `<res_dir>/fonts` a `<res_dir>/symbols/mzglyphs.ttf`.
 * Chybějící soubor nikdy neukončí proces:
 * - chybí-li Inter-Regular.ttf (nebo celý adresář), je základním písmem
 *   vestavěné bitmapové písmo ImGui a funkce vrátí false; ostatní soubory,
 *   které existují, se načtou a sloučí stejně (japonské znaky jen
 *   v rozsazích ImFontAtlas::GetGlyphRangesJapanese());
 * - chybí-li jiný soubor, příslušný zdroj se vynechá: ui_font_mono(),
 *   ui_font_bold() nebo ui_font_icons() pak vrací NULL.
 *
 * @param atlas   Atlas písem aktuálního kontextu ImGui; NULL = jen zapomene dříve načtená písma a vrátí false.
 * @param res_dir Adresář `ui_resources/imgui`; NULL nebo neexistující = jen vestavěné písmo.
 * @return true = základním písmem je Inter; false = vestavěné písmo ImGui
 *         (volající má ohlásit chybějící soubory).
 * @pre UI vlákno; atlas je prázdný (bez písem) a není zamčený.
 * @post Atlas má aspoň jedno písmo; první je základní. Dříve vrácené
 *       ukazatele ui_font_*() a overlay_font_*() se už nepoužívají.
 */
bool ui_fonts_load(ImFontAtlas *atlas, const char *res_dir);

/**
 * @brief Neproporcionální písmo UI (JetBrains Mono se znaky Sharp z mzglyphs) pro hex výpisy, adresy a cesty.
 * @return Písmo; NULL = soubor písma chybí nebo ui_fonts_load() neproběhla
 *         (volající pak kreslí základním písmem).
 */
ImFont *ui_font_mono(void);

/**
 * @brief Základní písmo UI (Inter, případně náhradní vestavěné písmo), jak ho ImGui používá bez PushFont().
 *
 * Pro návrat k základnímu písmu uvnitř oblasti kreslené jiným písmem
 * (ImGui::PushFont(ui_font_text(), 0.0f)).
 *
 * @return Výchozí písmo aktuálního kontextu ImGui; NULL = kontext chybí nebo atlas nemá žádné písmo.
 */
ImFont *ui_font_text(void);

/**
 * @brief Tučnější písmo UI (Inter SemiBold).
 * @return Písmo; NULL = soubor písma chybí nebo ui_fonts_load() neproběhla.
 */
ImFont *ui_font_bold(void);

/**
 * @brief Písmo ikon Lucide (kódy ICON_LC_* z ui-imgui/overlay/res/IconsLucide.h).
 *
 * Ikona se kreslí jako znak tímto písmem; do textu kresleného základním
 * písmem se kód ikony vložit nedá (na stejných kódových bodech má znaky
 * Sharp).
 *
 * @return Písmo; NULL = soubor písma chybí nebo ui_fonts_load() neproběhla.
 */
ImFont *ui_font_icons(void);

/**
 * @brief Po dobu života objektu kreslí neproporcionálním písmem UI v právě platné velikosti.
 *
 * Pro sloupce čísel, adres a bajtů, které se skládají pod sebe a potřebují
 * stejně široké znaky. Chybí-li neproporcionální písmo (ui_font_mono()
 * vrací NULL), objekt nedělá nic a kreslí se základním písmem.
 *
 * @pre UI vlákno, uvnitř snímku ImGui. Objekty se ruší v opačném pořadí,
 *      než vznikly (zásobník písem ImGui).
 * @invariant Písmo vložené konstruktorem vyjme destruktor; objekt se nekopíruje.
 */
class UiMonoFontScope {
public:
    UiMonoFontScope() : m_pushed(ui_font_mono() != NULL)
    {
        if (m_pushed) ImGui::PushFont(ui_font_mono(), 0.0f);
    }
    ~UiMonoFontScope()
    {
        if (m_pushed) ImGui::PopFont();
    }
    UiMonoFontScope(const UiMonoFontScope &) = delete;
    UiMonoFontScope &operator=(const UiMonoFontScope &) = delete;

private:
    bool m_pushed; /**< konstruktor písmo vložil a destruktor ho vyjme */
};

/**
 * @brief Po dobu života objektu kreslí základním písmem UI v právě platné velikosti.
 *
 * Protějšek UiMonoFontScope: uvnitř oblasti kreslené neproporcionálním
 * písmem vrací základní písmo pro popisky, nabídky a tooltipy.
 *
 * @pre UI vlákno, uvnitř snímku ImGui. Objekty se ruší v opačném pořadí, než vznikly.
 * @invariant Písmo vložené konstruktorem vyjme destruktor; objekt se nekopíruje.
 */
class UiTextFontScope {
public:
    UiTextFontScope() : m_pushed(ui_font_text() != NULL)
    {
        if (m_pushed) ImGui::PushFont(ui_font_text(), 0.0f);
    }
    ~UiTextFontScope()
    {
        if (m_pushed) ImGui::PopFont();
    }
    UiTextFontScope(const UiTextFontScope &) = delete;
    UiTextFontScope &operator=(const UiTextFontScope &) = delete;

private:
    bool m_pushed; /**< konstruktor písmo vložil a destruktor ho vyjme */
};

/**
 * @brief Okno bubliny (ImGui::BeginTooltip()) se základním nebo neproporcionálním písmem UI po dobu života objektu.
 *
 * Bezpečná náhrada dvojice BeginTooltip() / EndTooltip() s písmem uvnitř.
 * Písmo a zalamování patří oknu bubliny: musí se vyjmout dřív, než okno
 * skončí. Blok `if (ImGui::BeginTooltip()) { UiTextFontScope f; ...;
 * ImGui::EndTooltip(); }` vyjme písmo až po EndTooltip(); ImGui pak v End()
 * okna bubliny hlásí "Missing PopFont()" a ladicí build skončí assertem
 * (a po návratu by destruktor vyjmul písmo volajícího). Tento objekt
 * vkládá i vyjímá vše sám ve správném pořadí: konstruktor otevře bublinu,
 * vloží písmo a zalamování, destruktor je vyjme a teprve pak volá
 * EndTooltip().
 *
 * Bublina se zalamuje VŽDY, na jedinou šířku UI_TOOLTIP_WRAP (logické px):
 * dlouhý nebo přeložený text tak nikdy neroztáhne bublinu přes obrazovku.
 * Je to jediná cesta k bublině v src/ui-imgui (spolu s ui_tooltip()
 * a ui_tooltip_show(), které ji používají); přímé ImGui::SetTooltip(),
 * SetItemTooltip(), BeginTooltip() a BeginItemTooltip() test
 * ui-tooltip-lint odmítne.
 *
 * Použití (obsah bubliny jen při true):
 * @code
 * if (UiTooltipScope tip{}) {
 *     ImGui::TextUnformatted(text);
 * }
 * @endcode
 * Uvnitř bloku se nevolá ImGui::EndTooltip() ani se nevytváří další
 * UiTextFontScope / UiMonoFontScope (hlídá test ui-tooltip-lint).
 *
 * @pre UI vlákno, uvnitř snímku ImGui. Objekty se ruší v opačném pořadí, než vznikly.
 * @invariant Bublinu otevřenou konstruktorem zavře destruktor; písmo a zalamování
 *            vložené konstruktorem se vyjmou před EndTooltip(). Objekt se nekopíruje.
 */
class UiTooltipScope {
public:
    /**
     * @brief Otevře bublinu a vloží do ní písmo UI a zalamování na UI_TOOLTIP_WRAP.
     * @param mono    true = neproporcionální písmo (ui_font_mono()), false = základní písmo (ui_font_text()).
     *                Chybí-li písmo, kreslí se písmem, které platí.
     * @param font_size Velikost písma bubliny v logických px (ImGui::PushFont(); měřítko UI přidává ImGui);
     *                0 = velikost, která právě platí. Bublina nad oblastí kreslenou menším písmem (výpis
     *                Disassembly) jí vrací základní velikost UI_FONT_BASE: okno bubliny přebírá velikost
     *                písma ze zásobníku písem ImGui.
     */
    explicit UiTooltipScope(bool mono = false, float font_size = 0.0f)
        : m_open(ImGui::BeginTooltip()), m_font(false), m_wrap(false)
    {
        if (!m_open) return;
        ImFont *font = mono ? ui_font_mono() : ui_font_text();
        if (font || font_size > 0.0f) {
            /* PushFont(NULL, velikost) ponechá platné písmo a změní jen velikost */
            ImGui::PushFont(font, font_size);
            m_font = true;
        }
        /* lokální X okna bubliny; šířka okna tak nepřesáhne UI_TOOLTIP_WRAP + pravý okraj okna */
        ImGui::PushTextWrapPos(ui_px(UI_TOOLTIP_WRAP));
        m_wrap = true;
    }
    /** @brief Vyjme zalamování a písmo, pak zavře bublinu (EndTooltip()). */
    ~UiTooltipScope()
    {
        if (m_wrap) ImGui::PopTextWrapPos();
        if (m_font) ImGui::PopFont();
        if (m_open) ImGui::EndTooltip();
    }
    /** @brief true = bublina je otevřená a obsah se má kreslit. */
    explicit operator bool() const { return m_open; }
    UiTooltipScope(const UiTooltipScope &) = delete;
    UiTooltipScope &operator=(const UiTooltipScope &) = delete;

private:
    bool m_open; /**< BeginTooltip() vrátil true; destruktor volá EndTooltip() */
    bool m_font; /**< konstruktor vložil písmo */
    bool m_wrap; /**< konstruktor vložil zalamování */
};

#endif /* UI_FONTS_H */
