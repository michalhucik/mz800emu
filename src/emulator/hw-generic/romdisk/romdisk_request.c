/**
 * @file romdisk_request.c
 * @brief Zásahy GUI do ROM disku přes emu vlákno (kontrakt v romdisk_request.h).
 *
 * Argumenty zásahu (st_DEVICE_REQ_ARGS): i[0] = stav, báze nebo příznak
 * připojení, str = cesta k obrazu.
 */

#include "romdisk.h"
#include "romdisk_request.h"

#if CFG_HWEXT_HAVE_ROMDISK

#include "device_request.h"


/** @brief Zásah: stav (i[0] en_ROMDISK_STATE). */
static int romdisk_request_exec_set_state(const st_DEVICE_REQ_ARGS *a)
{
    return romdisk_set_state((en_ROMDISK_STATE)a->i[0]);
}


uint32_t romdisk_request_set_state(int state)
{
    if (state < 0 || state >= ROMDISK_STATE_COUNT) return 0;
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = state;
    return device_request_submit("romdisk_set_state", romdisk_request_exec_set_state, &a);
}


/** @brief Zásah: báze (i[0] 0F8h / 0A8h). */
static int romdisk_request_exec_set_base(const st_DEVICE_REQ_ARGS *a)
{
    return romdisk_set_base((unsigned)a->i[0]);
}


uint32_t romdisk_request_set_base(unsigned base)
{
    if (base != ROMDISK_BASE_F8 && base != ROMDISK_BASE_A8) return 0;
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = (int)base;
    return device_request_submit("romdisk_set_base", romdisk_request_exec_set_base, &a);
}


/** @brief Zásah: volba zavaděče MZF (i[0] 0/1, plán R4). */
static int romdisk_request_exec_set_mzf_loader(const st_DEVICE_REQ_ARGS *a)
{
    return romdisk_set_mzf_loader(a->i[0]);
}


uint32_t romdisk_request_set_mzf_loader(int on)
{
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = on ? 1 : 0;
    return device_request_submit("romdisk_set_mzf_loader", romdisk_request_exec_set_mzf_loader, &a);
}


/**
 * @brief Zásah: soubor (str) a připojení (i[0] 0/1).
 *
 * Připojí jen soubor, který jde použít (plán R2: Connected jen se souborem);
 * jinak zůstane stav, jak ho nechal romdisk_set_file().
 */
static int romdisk_request_exec_set_file(const st_DEVICE_REQ_ARGS *a)
{
    int rc = romdisk_set_file(a->str);
    if (a->i[0] && (rc == 0) && g_romdisk.image_size && (g_romdisk.state != ROMDISK_STATE_CONNECTED))
    {
        rc = romdisk_set_state(ROMDISK_STATE_CONNECTED);
    };
    return rc;
}


uint32_t romdisk_request_set_file(const char *path, int connect)
{
    if (!path) return 0;
    st_DEVICE_REQ_ARGS a;
    if (!device_request_args_set_str(&a, path)) return 0; /* delší cestu neořezávat */
    a.i[0] = connect ? 1 : 0;
    return device_request_submit("romdisk_set_file", romdisk_request_exec_set_file, &a);
}

#endif /* CFG_HWEXT_HAVE_ROMDISK */
