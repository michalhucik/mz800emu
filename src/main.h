#ifndef MAIN_H
#define MAIN_H

#include <stdbool.h>
#include "mzarch/mzarch_config.h"
#include "app/app.h"
/**
 * @brief Aplikace sdlapp (hlavní smyčka, okna, cesty); úplný typ je v libs/sdlapp/sdlapp.h.
 *
 * main.h záměrně nevkládá libs/sdlapp/sdlapp.h: ta vkládá SDL3/SDL.h a s ním
 * (v MinGW) hlavičky procesorových rozšíření, což zhruba zdvojnásobí dobu
 * překladu každého souboru jádra. Kdo volá sdlapp_*() nebo čte členy
 * g_sdlapp, vloží si libs/sdlapp/sdlapp.h sám.
 */
typedef struct SdlApp SdlApp;

/**
 * @brief Jediná instance aplikace sdlapp.
 *
 * Definuje ji main.c (NULL, dokud ji main() nebo mcp_pipe_main() nevytvoří
 * voláním sdlapp_new()); testy mají vlastní definici ve frameworku.
 */
extern SdlApp *g_sdlapp;

/**
 * @brief Nejdelší čekání hlavní smyčky na událost SDL bez okna [ms].
 *
 * V režimech --headless a --mcp-pipe běží smyčka v režimu SDLAPP_LOOP_WAIT_TIMEOUT místo aktivního
 * pollingu. Události (časovače sdlapp, ukončení) čekání probudí hned; hodnota
 * určuje jen nejdelší prodlevu, než si smyčka všimne sdlapp_quit() z jiného
 * vlákna (ten událost nevloží).
 */
#define MAIN_HEADLESS_LOOP_WAIT_MS 20

#ifdef __cplusplus
extern "C"
{
#endif
    
#ifdef __cplusplus
}
#endif


#endif // MAIN_H
