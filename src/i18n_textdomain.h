/**
 * @file i18n_textdomain.h
 * @brief Jméno textové domény gettextu pro překládaný emulátor.
 *
 * Odděleno od i18n.h, protože závisí na architektuře (MZARCH_NAME). Vkládá
 * ji jen kód, který doménu váže na adresář katalogů (i18n.c a testy);
 * překladová makra z i18n.h jméno domény nepotřebují.
 */
#ifndef I18N_TEXTDOMAIN_H
#define I18N_TEXTDOMAIN_H

/**
 * @brief Textová doména: "mz800emu", "mz700emu" nebo "mz1500emu".
 *
 * Odvozena z MZARCH_NAME ("mz800" -> "mz800emu"); bez MZARCH_NAME "mz800emu".
 */
#ifdef MZARCH_NAME
#define I18N_TEXTDOMAIN MZARCH_NAME "emu"
#else
#define I18N_TEXTDOMAIN "mz800emu"
#endif

#endif /* I18N_TEXTDOMAIN_H */
