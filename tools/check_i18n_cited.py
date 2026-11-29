#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Kontrola, že nápovědy citují hodnoty roletek a přepínačů tak, jak je prvek zobrazuje (`make test-i18n-cited`).

Nápověda (značka "?" vedle prvku) často vypisuje hodnoty sousední roletky,
např. "Single = ..., Range = ..., Mask = ..." u režimu porovnání v editoru
breakpointů. Když katalog přeloží hodnoty v roletce, ale v nápovědě nechá
anglické (nebo jinak přeložené) hodnoty, uživatel nenajde, co nápověda
popisuje. Kontrola proto pro každou dvojici nápověda - hodnoty z tabulky
CITED ověří ve všech jazycích a doménách:

- **efektivní text nápovědy** (překlad, nebo msgid, když překlad v .mo nebude)
  obsahuje **efektivní text každé citované hodnoty** - bez části za `##`
  (ImGui ID) a bez koncové závorky (`Low (0)` se cituje jako `Low`, `Signal
  (with trigger)` jako `Signal`); porovnává se bez ohledu na velikost písmen
  (anglické `SINGLE:` i `RANGE match` cituje hodnotu Single / Range);
- totéž platí pro msgid (kontrola tabulky: když se změní zdroj, tabulka se
  musí upravit, jinak kontrola selže);
- každá nápověda z tabulky existuje v každé doméně tolikrát, kolikrát
  tabulka čeká (předpona msgid musí být jednoznačná).

Hodnota v tabulce je msgid, nebo `Literal("...")` pro hodnotu, kterou prvek
zobrazuje nepřeloženou (identifikátor z jádra, např. zóna CPU_VIEW).
Kontrola ověří jen přítomnost hodnoty, ne gramatiku ani to, že ji nápověda
cituje všude (stačí jeden výskyt).

Použití:
    python3 tools/check_i18n_cited.py [<adresář locale>]   (výchozí src/locale)

Návratový kód: 0 = bez nálezu, 1 = nález (vypíše se), 2 = chybné volání,
chybějící katalog nebo chyba tabulky v msgid. Výpis je anglicky.

Licence: GPLv3
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import i18n_po  # noqa: E402


class Literal(str):
    """Hodnota, kterou prvek zobrazuje bez překladu (stejná ve všech jazycích)."""


#: Režimy porovnání (en_BP_MATCH_MODE) v editoru breakpointů.
_MM = ['Single', 'Range', 'Mask']
#: Podmínky spuštění signálu (trigger_label()).
_TRIG = ['Low (0)', 'High (1)', 'Rising', 'Falling', 'Changed']

#: Tabulka citací: (předpona msgid nápovědy, počet záznamů s touto předponou v doméně,
#: citované hodnoty). Zdroj: src/ui-imgui/debugger/breakpoints/bpt_edit_panel.cpp
#: a src/ui-imgui/topmenu/devices/menu_unicard.cpp.
CITED = [
    # režim porovnání: banka, adresa, port, vektor IM2, obsluha IM2 (row_match_mode())
    ('Single = trigger on exact bank ID', 1, _MM),
    ('Single = trigger only on exact value', 1, _MM),
    ('Single = trigger on exact port', 1, _MM),
    ('Single = trigger on exact vector address', 1, _MM),
    ('Single = trigger on exact ISR address', 1, _MM),
    # konec rozsahu a maska (row_end_or_mask())
    ('Upper bound for RANGE match (inclusive).', 3, ['Range']),
    ('AND mask for MASK match. Example: Bank=', 1, ['Mask']),
    ('AND mask for MASK match. Trigger when (value', 1, ['Mask', 'Single']),
    ('AND mask for MASK match. Example: Port=', 1, ['Mask']),
    ('AND mask for MASK match. Trigger when (vector', 1, ['Mask', 'Single']),
    ('AND mask for MASK match. Trigger when (isr', 1, ['Mask', 'Single']),
    # zóna (hodnoty z bp_zone_to_string() se nepřekládají) a "Adresa jako"
    ('Banking-aware filter.', 1, [Literal('CPU_VIEW')]),
    ('CPU view = Address is a Z80 address', 1, ['CPU view', 'Bank offset']),
    # šířka portu
    ('Port Mode:', 1, ['8-bit', '16-bit']),
    ('Z80 I/O port value. Width follows Port Mode', 1, ['8-bit', '16-bit']),
    # událost HW: druhy událostí (event_kind_section_label()) a podmínky spuštění
    ('Hardware event to monitor. Categorized:', 1,
     ['Signal (with trigger)', 'Change', 'Point (parametrized)'] + _TRIG),
    ('Trigger condition (only for Signal events)', 1, ['Signal (with trigger)'] + _TRIG),
    # práh SP
    ('SINGLE: SP value to cross down', 1, ['Single', 'Window']),
    ('Single = trigger when SP descends', 1, ['Single', 'Window']),
    # zdroje IRQ_SIG (zaškrtávací pole)
    ('Choose peripheral INT line sources', 1,
     ['PIOZ80 PORT_A##bpt_sig_pa', 'CTC2##bpt_sig_ctc2', 'FDC##bpt_sig_fdc', 'Other (bus latch)##bpt_sig_other']),
    # akce
    ('Reaction AFTER the trigger:', 1, ['Stop', 'Log only', 'Custom']),
    # Unicard: dotaz při nesouladu runtime na SD (src/ui-imgui/topmenu/devices/menu_unicard.cpp), cituje tlačítka
    ('[Reinitialize] overwrites the SD manager files', 1,
     ['Reinitialize##unicard_rt_reinit', 'Continue##unicard_rt_continue', 'Cancel##unicard_rt_cancel']),
    # Unicard: bublina podnabídky Managed FDC cituje její položku None (tamtéž, imgui_menu_unicard())
    ('Which FDC controller the Unicard API manages', 1, ['None']),
]

#: Koncová závorka hodnoty (i plnošířková), která se v nápovědě necituje.
_PAREN = re.compile(r'\s*[(（][^()（）]*[)）]\s*$')


def core(text):
    """Citovaná podoba hodnoty: bez ImGui ID za `##` a bez koncové závorky; malými písmeny."""
    text = text.split('##', 1)[0]
    stripped = _PAREN.sub('', text)
    return (stripped if stripped.strip() else text).strip().casefold()


def check_domain(entries, lang, dom, check_msgid):
    """Zkontroluje jeden katalog.

    @param entries     Záznamy katalogu (i18n_po.parse()).
    @param lang        Kód jazyka (jen do výpisu).
    @param dom         Doména (jen do výpisu).
    @param check_msgid True = ověřit i to, že msgid nápovědy cituje msgid hodnoty
                       (kontrola tabulky; stačí jednou na doménu, nad šablonou .pot).
    @return (nálezy, chyby tabulky): nálezy = seznam dvojic (klíč nápovědy, text pro výpis),
            klíč = (jazyk, doména, řádek nápovědy), jeden nález = jedna citovaná hodnota;
            chyby tabulky = seznam textů pro výpis.
    """
    findings, table_errors = [], []
    by_id = {}
    for e in entries:
        if not e.obsolete and e.ctxt is None and e.msgid:
            by_id[e.msgid] = e
    for prefix, count, values in CITED:
        helps = [e for mid, e in by_id.items() if mid.startswith(prefix)]
        if len(helps) != count:
            table_errors.append('%s/%s: %d entries start with "%s", expected %d' % (lang, dom, len(helps), prefix, count))
            continue
        for h in sorted(helps, key=lambda x: x.line):
            for v in values:
                if isinstance(v, Literal):
                    v_src, v_shown = str(v), str(v)
                else:
                    ve = by_id.get(v)
                    if ve is None:
                        table_errors.append('%s/%s: value msgid "%s" not found' % (lang, dom, v))
                        continue
                    v_src, v_shown = v, ve.effective()
                if check_msgid and core(v_src) not in h.msgid.casefold():
                    table_errors.append('%s/%s: msgid "%s..." does not quote "%s"' % (lang, dom, h.msgid[:50], core(v_src)))
                    continue
                if core(v_shown) not in h.effective().casefold():
                    findings.append(((lang, dom, h.line),
                                     '%s/%s.po:%d: help "%s..." does not quote "%s" as the control shows it ("%s")'
                                     % (lang, dom, h.line, h.msgid[:40], v_src.split('##', 1)[0],
                                        v_shown.split('##', 1)[0])))
    return findings, table_errors


def main(argv):
    """Vstupní bod; viz docstring modulu."""
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    if len(argv) > 2 or (len(argv) == 2 and argv[1] in ('-h', '--help')):
        print('usage: check_i18n_cited.py [<locale dir>]')
        return 2
    locale_dir = argv[1] if len(argv) == 2 else 'src/locale'
    print('=== i18n: values of controls quoted in help texts ===')
    errors, findings = [], []
    doms = i18n_po.domains(locale_dir)
    langs = i18n_po.languages(locale_dir)
    if not doms or not langs:
        errors.append('no .pot templates or no languages in %s' % locale_dir)
    for dom in doms:
        # angličtina = msgid ze šablony (kontrola tabulky i bez jazyků)
        pot = os.path.join(locale_dir, dom + '.pot')
        f, t = check_domain(i18n_po.parse(pot), 'en', dom, True)
        errors += t + [text for _, text in f]
        for lang in langs:
            path = i18n_po.catalog_path(locale_dir, lang, dom)
            if not os.path.isfile(path):
                errors.append('missing catalog %s' % path)
                continue
            f, t = check_domain(i18n_po.parse(path), lang, dom, False)
            findings += f
            errors += t
    for err in errors:
        print('ERROR: ' + err)
    for _, text in findings:
        print('  ' + text)
    if errors:
        print('FAIL: the table CITED in tools/check_i18n_cited.py does not match the sources or a catalog is missing')
        return 2
    # nález = jedna citovaná hodnota; nápověda (jazyk, doména, řádek) jich může mít víc
    helps = set(k for k, _ in findings)
    if findings:
        print('FAIL: %d help texts quote %d values differently from the control (%d languages, %d domains)'
              % (len(helps), len(findings), len(set(k[0] for k in helps)), len(set(k[1] for k in helps))))
        return 1
    # počty jedné domény jednoho jazyka podle tabulky (řádek tabulky může pokrýt víc nápověd)
    n_helps = sum(count for _, count, _ in CITED)
    n_values = sum(count * len(values) for _, count, values in CITED)
    print('PASS: %d help texts quote all %d values of their controls as the controls show them'
          ' (per language and domain; %d languages, %d domains)'
          % (n_helps, n_values, len(langs), len(doms)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
