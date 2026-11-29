/**
 * @file   mzfatal_imconfig.h
 * @brief  Konfigurace Dear ImGui dodaná zvenčí (IMGUI_USER_CONFIG): přesměrování IM_ASSERT.
 *
 * Hlavičku vkládá imgui.h místo úprav šablony imconfig.h. Definici
 * IMGUI_USER_CONFIG="libs/mzfatal/mzfatal_imconfig.h" nese cíl mzlib_imgui
 * jako PUBLIC (src/libs/CMakeLists.txt), takže ji dostane knihovna ImGui
 * i každý cíl, který ji linkuje (igfd, imwidgets, emulátor, testy UI).
 * Makro IM_ASSERT musí být ve všech překladových jednotkách shodné.
 *
 * Ladicí build: neúspěšný IM_ASSERT volá mzfatal_imgui_assert(), která
 * v neinteraktivním režimu chyb zapíše záznam a ukončí proces, jinak se
 * chová jako assert(). Build s NDEBUG: IM_ASSERT se nepřekládá a výraz se
 * nevyhodnocuje, stejně jako u assert().
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#ifndef MZFATAL_IMCONFIG_H
#define MZFATAL_IMCONFIG_H

/* imgui.h vkládá <assert.h> jen tehdy, když IM_ASSERT definuje sám; kód,
 * který na to spoléhá a volá assert() přímo (ImWidgets), ho potřebuje dál. */
#include <assert.h>

#include "libs/mzfatal/mzfatal.h"

/**
 * @brief Assert knihovny Dear ImGui.
 * @param _EXPR Výraz, který má platit. S NDEBUG se nevyhodnocuje.
 */
#ifdef NDEBUG
#define IM_ASSERT(_EXPR) ((void)0)
#else
#define IM_ASSERT(_EXPR) ((void)((!!(_EXPR)) || (mzfatal_imgui_assert(#_EXPR, __FILE__, __LINE__), 0)))
#endif

#endif /* MZFATAL_IMCONFIG_H */
