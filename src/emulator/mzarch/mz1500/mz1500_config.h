#ifndef MZ1500_CONFIG_H
#define MZ1500_CONFIG_H

/*
 * Platform suffix pro per-arch oddelene default soubory a adresare
 * (ramdisk image, Unicard SD root). Compile-time string literal pro
 * concat se zbytkem nazvu (= "rd-" MZ_PLATFORM_SUFFIX ".dat" apod.).
 */
#define MZ_PLATFORM_SUFFIX "mz1500"

/*
 * Konfiguracni vypnuti periferii MZ-1500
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
/* ROM Disk jen na MZ-800: báze porty SRAM 0F8h / 0A8h u tohoto stroje neuvádí */
#define CFG_HWEXT_HAVE_ROMDISK 0

#define HAVE_JOY 1

/* Z80 PIO: MZ-1500 ma Z80 PIO chip (joystick + keyboard interrupt) */
#define HAVE_PIOZ80 1

/* PSG: MZ-1500 ma stereo PSG (dva chipy SN76489 - L+R) */
#define HAVE_PSG 2

#endif /* MZ1500_CONFIG_H */
