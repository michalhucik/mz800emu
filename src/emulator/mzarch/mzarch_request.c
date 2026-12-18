/**
 * @file mzarch_request.c
 * @brief Zásahy GUI do přepínačů stroje přes emu vlákno (kontrakt v mzarch_request.h).
 *
 * Argumenty zásahu (st_DEVICE_REQ_ARGS): i[0] = hodnota volby.
 */

#include <stdio.h>
#include <glib.h>
#include <glib/gstdio.h>

#include "mzarch_request.h"
#include "mzarch.h"
#include "device_request.h"
#include "baseui/baseui.h"
#include "i18n.h"
#include "libs/mzf/mzf.h"
#include "mzarch_platform_functions.h"
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
#include "../debugger/dbgapi_cmdrq.h"
#endif

#if MZARCH == 800
#include "mz800/mz800_main.h"
#include "mz800/memory/mz800_memory.h"
#include "mz800/gdg/mz800_framebuffer.h"
#endif


/** @brief Zásah: poloha SW1 (i[0] en_MZ800_MODE_SW). */
static int mzarch_request_exec_mode_sw_set(const st_DEVICE_REQ_ARGS *a)
{
    mzarch_mode_sw_set((en_MZ800_MODE_SW)a->i[0]);
    return 0;
}


uint32_t mzarch_request_mode_sw_set(int mode)
{
    if (mode != MZ800_MODE_SW_MZ700 && mode != MZ800_MODE_SW_MZ800) return 0;
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = mode;
    return device_request_submit("mode_sw_set", mzarch_request_exec_mode_sw_set, &a);
}


#if MZARCH == 800
/** @brief Zásah: druhý PSG (i[0] 0/1). */
static int mzarch_request_exec_allow_psg1(const st_DEVICE_REQ_ARGS *a)
{
    mz800_mz800_hwcompat_allow_psg1(a->i[0] ? 1u : 0u);
    return 0;
}


uint32_t mzarch_request_allow_psg1(bool allow)
{
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = allow ? 1 : 0;
    return device_request_submit("allow_psg1", mzarch_request_exec_allow_psg1, &a);
}


/** @brief Zásah: rozšíření VRAM MZ-1R25 (i[0] 0/1). */
static int mzarch_request_exec_exvram(const st_DEVICE_REQ_ARGS *a)
{
    mz800_memory_set_exvram(a->i[0] ? 1u : 0u);
    /* obsah rovin III a IV se mění najednou: obraz celý znovu */
    g_framebuffer.screen_changes = SCRSTS_THIS_IS_CHANGED;
    return 0;
}


uint32_t mzarch_request_exvram(bool installed)
{
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = installed ? 1 : 0;
    return device_request_submit("exvram", mzarch_request_exec_exvram, &a);
}
#endif /* MZARCH == 800 */


/**
 * @brief Je v souboru celý program MZF (hlavička a tělo podle délky v ní)?
 * @param path Soubor (UTF-8).
 * @return true = ano; false = soubor nejde číst nebo je kratší.
 */
static bool mzarch_request_mzf_complete(const char *path)
{
    uint8_t hdr[sizeof(st_MZF_HEADER)];
    FILE *fp = g_fopen(path, "rb");
    if (!fp) return false;
    bool ok = fread(hdr, 1, sizeof(hdr), fp) == sizeof(hdr);
    if (ok)
    {
        /* délka těla je v hlavičce little-endian */
        const size_t at = offsetof(st_MZF_HEADER, fsize);
        const long need = (long)sizeof(hdr) + (hdr[at] | (hdr[at + 1] << 8));
        ok = fseek(fp, 0, SEEK_END) == 0 && ftell(fp) >= need;
    }
    fclose(fp);
    return ok;
}


/**
 * @brief Zásah: reset a spuštění MZF (str cesta).
 * @return 0 = spuštěno; -1 = soubor není celý program MZF, nic se nezměnilo.
 */
static int mzarch_request_exec_run_mzf(const st_DEVICE_REQ_ARGS *a)
{
    if (!mzarch_request_mzf_complete(a->str))
    {
        baseui_show_message_tr(true, N_("The file %s is not a complete MZF program."), a->str);
        return -1;
    }
    mzarch_main_reset_and_run_mzf(a->str, NULL);
    return 0;
}


uint32_t mzarch_request_run_mzf(const char *path)
{
    if (!path || !path[0]) return 0;
    st_DEVICE_REQ_ARGS a;
    if (!device_request_args_set_str(&a, path)) return 0;
    return device_request_submit("run_mzf", mzarch_request_exec_run_mzf, &a);
}


void mzarch_request_user_reset(void)
{
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    dbgapi_note_user_action("reset");
#endif
    mzarch_platform_fn_reset_request();
}
