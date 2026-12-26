/**
 * @file mzarch_common_guard.h
 * @brief Stráž společného kódu: zakáže makra architektury a televizní normy.
 *
 * Soubory ze seznamu cmake/CommonSources.cmake se překládají jen jednou
 * a jejich objekt se linkuje do všech emulátorů (mz800emu, mz1500emu,
 * mz700emu-pal, mz700emu-ntsc). Smí to být jen soubory, jejichž překlad na
 * architektuře ani televizní normě nezávisí. Tuto hlavičku jim překladač
 * vloží sám před první řádek (volba -include v cmake/AddMzEmu.cmake).
 *
 * Po `#pragma GCC poison` je každý výskyt uvedeného identifikátoru chybou
 * překladu, i v `#if`, `#ifdef` a v těle makra. Společný soubor tedy nesmí
 * vložit ani hlavičku, která se podle architektury větví (main.h,
 * mzarch/mzarch_config.h, ...).
 *
 * Když se tu překlad zastaví: soubor (nebo hlavička, kterou nově vkládá)
 * začal záviset na architektuře. Buď závislost odstraň, nebo soubor vyřaď
 * ze seznamu cmake/CommonSources.cmake; pak se zase překládá pro každý
 * emulátor zvlášť.
 *
 * Makra MZTVSYS_PAL a MZTVSYS_NTSC zakázaná nejsou; ve společné knihovně
 * nejsou definovaná, ale jejich hodnota (50 a 60) je pro všechny emulátory
 * stejná.
 */
#ifndef MZARCH_COMMON_GUARD_H
#define MZARCH_COMMON_GUARD_H

#pragma GCC poison MZARCH MZARCH_NAME MZTVSYS MZTVSYS_NAME

#endif /* MZARCH_COMMON_GUARD_H */
