#ifndef MAIN_H
#define MAIN_H

#include <stdbool.h>
#include "mzarch/mzarch_config.h"
#include "app/app.h"
#include "libs/sdlapp/sdlapp.h"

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
