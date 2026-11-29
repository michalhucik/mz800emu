/**
 * @file   test_tooltip_lint.cpp
 * @brief  Kontrola zdrojů UI: bubliny jen přes sdílené prvky se zalamováním, písmo *FontScope ne uvnitř bloku bubliny.
 *
 * Druhá kontrola (S12 Z1): src/ui-imgui nesmí volat ImGui::SetTooltip(),
 * SetItemTooltip(), BeginTooltip() ani BeginItemTooltip() přímo. Bublina
 * jde jen přes ui_tooltip(), ui_tooltip_show() (a tvary s formátem) nebo
 * UiTooltipScope, které zalamují na jedinou šířku UI_TOOLTIP_WRAP;
 * nezalamovanou bublinu tak nejde přidat. Výjimky: k_direct_allowed.
 *
 * Objekt UiTextFontScope / UiMonoFontScope (a obdobné *FontScope) vyjme
 * písmo až v destruktoru. Vznikne-li uvnitř bloku bubliny, vyjme písmo
 * snadno až po EndTooltip(): ImGui pak v End() okna bubliny hlásí
 * "Missing PopFont()" a ladicí build aplikace skončí assertem (S7 Z3b:
 * čtyři takové bubliny v debuggeru). Bezpečná cesta je UiTooltipScope
 * (ui_fonts.h), který písmo i zalamování vyjme před EndTooltip() sám.
 *
 * Test projde všechny .cpp a .h v src/ui-imgui (bez komentářů a řetězců)
 * a u každého volání BeginTooltip() / BeginItemTooltip() hledá do
 * nejbližšího EndTooltip() deklaraci objektu *FontScope. Kontrolu jde
 * pustit i nad jiným stromem: proměnná prostředí MZTEST_LINT_UI_DIR
 * (adresář, který odpovídá src/ui-imgui).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

extern "C" {
#include "unity.h"
}

/** @brief Příprava před testem (rozhraní Unity). */
void setUp(void) {}

/** @brief Úklid po testu (rozhraní Unity). */
void tearDown(void) {}

/**
 * @brief Nahradí komentáře, řetězce a znakové literály mezerami (konce řádků zůstanou, čísla řádků sedí).
 * @param src Zdrojový text C/C++.
 * @return Text stejné délky bez komentářů a literálů.
 */
static std::string tl_strip(const std::string &src)
{
    std::string out = src;
    enum { CODE, LINE_COMMENT, BLOCK_COMMENT, STRING, CHAR } st = CODE;
    for (size_t i = 0; i < src.size(); i++) {
        const char c = src[i];
        const char n = (i + 1 < src.size()) ? src[i + 1] : '\0';
        switch (st) {
            case CODE:
                if (c == '/' && n == '/') {
                    st = LINE_COMMENT;
                    out[i] = ' ';
                } else if (c == '/' && n == '*') {
                    st = BLOCK_COMMENT;
                    out[i] = ' ';
                    out[i + 1] = ' ';
                    i++;
                } else if (c == '"') {
                    st = STRING;
                } else if (c == '\'') {
                    st = CHAR;
                }
                break;
            case LINE_COMMENT:
                if (c == '\n') st = CODE;
                else out[i] = ' ';
                break;
            case BLOCK_COMMENT:
                if (c == '*' && n == '/') {
                    out[i] = ' ';
                    out[i + 1] = ' ';
                    i++;
                    st = CODE;
                } else if (c != '\n') {
                    out[i] = ' ';
                }
                break;
            case STRING:
            case CHAR:
                if (c == '\\') {
                    out[i] = ' ';
                    if (i + 1 < src.size() && src[i + 1] != '\n') out[i + 1] = ' ';
                    i++;
                } else if ((st == STRING && c == '"') || (st == CHAR && c == '\'')) {
                    st = CODE;
                } else if (c != '\n') {
                    out[i] = ' ';
                }
                break;
        }
    }
    return out;
}

/**
 * @brief Najde v textu objekty *FontScope deklarované uvnitř bloků bubliny.
 * @param src  Zdrojový text (s komentáři; odstraní je tl_strip()).
 * @param name Jméno souboru do hlášení.
 * @param[out] report Řádky "soubor:řádek: ..." pro každý nález (doplňuje se).
 * @return Počet nálezů.
 */
static int tl_scan(const std::string &src, const std::string &name, std::vector<std::string> &report)
{
    static const std::regex k_begin("\\b(BeginTooltip|BeginItemTooltip)\\s*\\(");
    static const std::regex k_end("\\bEndTooltip\\s*\\(");
    static const std::regex k_scope("\\b\\w*FontScope\\s+\\w+\\s*[;({]");
    const std::string code = tl_strip(src);
    int found = 0;
    for (std::sregex_iterator it(code.begin(), code.end(), k_begin), end; it != end; ++it) {
        const size_t from = (size_t)(it->position() + it->length());
        std::smatch m_end;
        std::string::const_iterator stop = code.end();
        if (std::regex_search(code.cbegin() + (std::ptrdiff_t)from, code.cend(), m_end, k_end)) stop = m_end[0].first;
        std::smatch m_scope;
        if (std::regex_search(code.cbegin() + (std::ptrdiff_t)from, stop, m_scope, k_scope)) {
            const size_t at = (size_t)(m_scope[0].first - code.cbegin());
            const long line = 1 + (long)std::count(code.begin(), code.begin() + (std::ptrdiff_t)at, '\n');
            report.push_back(name + ":" + std::to_string(line) + ": font scope inside a tooltip block (use UiTooltipScope)");
            found++;
        }
    }
    return found;
}

/**
 * @brief Soubory, které smějí volat bublinu ImGui přímo (cesta od src/ui-imgui, lomítka).
 *
 * ui_fonts.h obsahuje UiTooltipScope (jediné místo s BeginTooltip() pro
 * okna), overlay_widgets.cpp sdílenou bublinu overlay menu s vlastním
 * písmem a zalomením OVL_TOOLTIP_WRAP.
 */
static const char *const k_direct_allowed[] = {
    "uikit/ui_fonts.h",
    "overlay/overlay_widgets.cpp",
};

/**
 * @brief Najde přímá volání bubliny ImGui (S12 Z1): SetTooltip(), SetItemTooltip(), BeginTooltip(), BeginItemTooltip().
 *
 * Přímé volání obchází sdílený prvek se zalamováním (UiTooltipScope,
 * ui_tooltip(), ui_tooltip_show()): dlouhý nebo přeložený text pak bublinu
 * roztáhne přes celou obrazovku. Hledá se i BeginTooltipEx() a SetTooltipV().
 *
 * @param src  Zdrojový text (s komentáři; odstraní je tl_strip()).
 * @param name Jméno souboru do hlášení (cesta od src/ui-imgui).
 * @param[out] report Řádky "soubor:řádek: ..." pro každý nález (doplňuje se).
 * @return Počet nálezů; soubory z k_direct_allowed vždy 0.
 */
static int tl_scan_direct(const std::string &src, const std::string &name, std::vector<std::string> &report)
{
    for (const char *ok : k_direct_allowed)
        if (name == ok) return 0;
    static const std::regex k_direct("\\b(SetTooltip|SetTooltipV|SetItemTooltip|SetItemTooltipV|BeginTooltip|BeginTooltipEx|BeginItemTooltip)\\s*\\(");
    const std::string code = tl_strip(src);
    int found = 0;
    for (std::sregex_iterator it(code.begin(), code.end(), k_direct), end; it != end; ++it) {
        const long line = 1 + (long)std::count(code.begin(), code.begin() + (std::ptrdiff_t)it->position(), '\n');
        report.push_back(name + ":" + std::to_string(line) + ": direct ImGui tooltip call " + (*it)[1].str() +
                         "() (use ui_tooltip(), ui_tooltip_show() or UiTooltipScope)");
        found++;
    }
    return found;
}

/** @brief Kontrola přímých volání najde všechny čtyři tvary a nehlásí sdílené prvky, komentáře, řetězce ani povolené soubory. */
static void test_lint_detects_direct_calls(void)
{
    std::vector<std::string> rep;
    const std::string bad = "void f(){ if (ImGui::IsItemHovered()) ImGui::SetTooltip(\"%s\", t);\n"
                            " ImGui::SetItemTooltip (\"x\");\n"
                            " if (ImGui::BeginTooltip()) { ImGui::EndTooltip(); }\n"
                            " if (ImGui::BeginItemTooltip()) { ImGui::EndTooltip(); } }\n";
    TEST_ASSERT_EQUAL_INT_MESSAGE(4, tl_scan_direct(bad, "x/bad.cpp", rep), "all four direct tooltip calls must be found");
    TEST_ASSERT_EQUAL_INT(4, (int)rep.size());
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(rep[1].c_str(), "x/bad.cpp:2:"), "the finding carries the file and the line");
    const std::string good = "/* ImGui::SetTooltip(\"a\"); */ // BeginTooltip()\n"
                             "void g(){ ui_tooltip(\"SetTooltip(x)\"); ui_tooltip_show(t); ui_tooltipf(\"%d\", 1);\n"
                             " if (UiTooltipScope tip{}) { ImGui::TextUnformatted(t); } ovl_tooltip(t); }\n";
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, tl_scan_direct(good, "x/good.cpp", rep), "shared elements, comments and strings are fine");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, tl_scan_direct(bad, "uikit/ui_fonts.h", rep), "the file of UiTooltipScope is allowed");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, tl_scan_direct(bad, "overlay/overlay_widgets.cpp", rep), "the overlay tooltip is allowed");
}

/** @brief Žádný soubor src/ui-imgui nevolá bublinu ImGui přímo, mimo sdílené prvky (S12 Z1). */
static void test_ui_sources_no_direct_tooltip(void)
{
    const char *env = getenv("MZTEST_LINT_UI_DIR");
    const std::filesystem::path root = (env && *env) ? std::filesystem::path(env) : std::filesystem::path(MZTEST_SRC_DIR "/src/ui-imgui");
    TEST_ASSERT_TRUE_MESSAGE(std::filesystem::is_directory(root), "the UI source directory must exist");
    std::vector<std::string> rep;
    int files = 0, found = 0;
    for (const auto &e : std::filesystem::recursive_directory_iterator(root)) {
        if (!e.is_regular_file()) continue;
        const std::string ext = e.path().extension().string();
        if (ext != ".cpp" && ext != ".h" && ext != ".hpp") continue;
        std::ifstream in(e.path(), std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        found += tl_scan_direct(ss.str(), std::filesystem::relative(e.path(), root).generic_string(), rep);
        files++;
    }
    for (const std::string &r : rep) printf("%s\n", r.c_str());
    printf("tooltip lint (direct calls): %d files, %d findings\n", files, found);
    TEST_ASSERT_TRUE_MESSAGE(files > 100, "the scan must see the UI sources");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, found, "direct ImGui tooltip call, see the list above");
}

/** @brief Kontrola sama najde chybný vzor a nehlásí správné zápisy (komentář, vnořený blok mimo bublinu, UiTooltipScope). */
static void test_lint_detects_pattern(void)
{
    std::vector<std::string> rep;
    const std::string bad = "void f(){ if (ImGui::BeginTooltip()) { UiTextFontScope font; ImGui::Text(\"x\"); ImGui::EndTooltip(); } }\n";
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, tl_scan(bad, "bad", rep), "the font scope over EndTooltip() must be found");
    const std::string bad_nested = "void f(){ if (!ImGui::BeginTooltip()) return; { UiMonoFontScope m; } ImGui::EndTooltip(); }\n";
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, tl_scan(bad_nested, "nested", rep), "a scope inside the tooltip block is not allowed at all");
    const std::string good = "/* if (ImGui::BeginTooltip()) { UiTextFontScope f; } */\n"
                             "void g(){ UiMonoFontScope m; if (UiTooltipScope tip{1.0f}) { ImGui::Text(\"BeginTooltip() UiTextFontScope f;\"); } }\n"
                             "void h(){ if (ImGui::BeginTooltip()) { ImGui::Text(\"a\"); ImGui::EndTooltip(); } UiTextFontScope later; }\n";
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, tl_scan(good, "good", rep), "comments, strings, scopes outside tooltips and UiTooltipScope are fine");
}

/** @brief Žádný soubor src/ui-imgui nemá objekt *FontScope uvnitř bloku BeginTooltip() ... EndTooltip(). */
static void test_ui_sources_no_font_scope_in_tooltip(void)
{
    const char *env = getenv("MZTEST_LINT_UI_DIR");
    const std::filesystem::path root = (env && *env) ? std::filesystem::path(env) : std::filesystem::path(MZTEST_SRC_DIR "/src/ui-imgui");
    TEST_ASSERT_TRUE_MESSAGE(std::filesystem::is_directory(root), "the UI source directory must exist");
    std::vector<std::string> rep;
    int files = 0, found = 0;
    for (const auto &e : std::filesystem::recursive_directory_iterator(root)) {
        if (!e.is_regular_file()) continue;
        const std::string ext = e.path().extension().string();
        if (ext != ".cpp" && ext != ".h") continue;
        std::ifstream in(e.path(), std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        found += tl_scan(ss.str(), std::filesystem::relative(e.path(), root).generic_string(), rep);
        files++;
    }
    for (const std::string &r : rep) printf("%s\n", r.c_str());
    printf("tooltip lint: %d files, %d findings\n", files, found);
    TEST_ASSERT_TRUE_MESSAGE(files > 100, "the scan must see the UI sources");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, found, "font scope inside a tooltip block, see the list above");
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_lint_detects_pattern);
    RUN_TEST(test_ui_sources_no_font_scope_in_tooltip);
    RUN_TEST(test_lint_detects_direct_calls);
    RUN_TEST(test_ui_sources_no_direct_tooltip);
    return UNITY_END();
}
