#ifndef MZ800_CONFIG_H
#define MZ800_CONFIG_H

/*
 * Platform suffix pro per-arch oddelene default soubory a adresare
 * (ramdisk image, Unicard SD root). Compile-time string literal pro
 * concat se zbytkem nazvu (= "rd-" MZ_PLATFORM_SUFFIX ".dat" apod.).
 */
#define MZ_PLATFORM_SUFFIX "mz800"

/*
 * Konfiguracni vypnuti periferii MZ-800
 * =======================================
 *
 * Nastavuje se 1, nebo 0
 *
 */
#define CFG_HWEXT_HAVE_FDC 1
#define CFG_HWEXT_HAVE_IDE8 1
#define CFG_HWEXT_HAVE_GIDE 1
#define CFG_HWEXT_HAVE_RAMDISK 1
#define CFG_HWEXT_HAVE_QDISK 1
/* ROM Disk (kazeta SRAM/ROM na 0F8h nebo 0A8h, romdisk.h): porty SRAM
 * a autoboot IPL zná báze jen u MZ-800 (hw/04-io-ports.md, hw/22-ramdisk.md) */
#define CFG_HWEXT_HAVE_ROMDISK 1

#define HAVE_PIOZ80 1
#define HAVE_JOY 1

/* PSG: MZ-800 nativne mono PSG (SN76489), ale HW experiment allow_psg1
 * umoznuje za behu pripojit druhy PSG → stereo. HAVE_PSG=2 znamena
 * "max pocet PSG instanci compile-time", runtime g_psg_module.stereo
 * rozhoduje aktualni stav. */
#define HAVE_PSG 2

#endif /* MZ800_CONFIG_H */
