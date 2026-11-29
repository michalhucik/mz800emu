#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Kontrola písma překladů v jazycích s jiným písmem než latinkou (`make test-i18n-script`).

Pro každý nastavený jazyk (slovník SCRIPTS: ukrajinština = cyrilice,
japonština = kana a kanji) projde msgstr všech domén (šablony
`<locale>/*.pot`, tedy mz800emu, mz700emu, mz1500emu) a ohlásí:

- **slovo latinkou, které není v msgid** (bez ohledu na velikost písmen) ani
  v seznamu povolených slov jazyka - typicky zbytek strojového překladu
  (česká slova jako "je", "vzor", "Historie") nebo nepřeložené anglické slovo;
- **slovo smíšeného písma** (latinka i písmo jazyka v jednom slově) - jde
  o záměnu podobných písmen (i / і, a / а, u / и, y / у ...), kterou oko nevidí.
  Jen v režimu jazyka `mixed = True` (ukrajinština). Japonština je v režimu
  jen latinky (`mixed = False`): latinka se v ní píše přímo vedle kany a kanji
  bez mezery (`ROMファイル`), slovo je tam jen souvislý úsek latinky a smíšené
  písmo se nehledá.

Z msgstr se před kontrolou vypouští escape sekvence (`\\n`, `\\t`, `\\"`, `\\\\`),
formátové specifikátory printf, u msgid s `##` (ImGui ID) část od `##`
a povolená spojení slov jazyka (položky povolených slov s jiným znakem než
písmenem, např. citace "Sharp's Men").
Zastaralé záznamy a záznamy bez překladu se přeskakují; fuzzy záznamy se
kontrolují (překladatel je má dokončit, ne zahodit).

Použití:
    python3 tools/check_i18n_script.py [<adresář locale>]   (výchozí src/locale)
    python3 tools/check_i18n_script.py --self-test

Návratový kód: 0 = bez nálezu, 1 = nález (vypíše se), 2 = chybné volání nebo
chybějící katalog. Výpis je anglicky (texty nástrojů), komentáře česky.

Licence: GPLv3
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import i18n_po  # noqa: E402

#: Latinka (jen základní ASCII písmena - jiná latinka se v katalozích nevyskytuje).
LATIN = re.compile(r"[A-Za-z]")
#: Slovo latinkou (číslice, podtržítko a ostatní znaky slovo dělí).
LATIN_WORD = re.compile(r"[A-Za-z]+")
#: Escape sekvence v řetězci .po.
ESC = re.compile(r'\\[ntr"\\]')
#: Formátový specifikátor printf (bez %%, to slovo netvoří).
FMT = re.compile(r'%[-+ #0-9.]*(?:hh|h|ll|l|z|j|t)?[diouxXsScfFeEgGp]')

#: Nastavení jazyků: kód jazyka -> slovník
#:   script  - jméno písma (jen do výpisu),
#:   letters - rozsahy písmen písma jazyka pro třídu znaků regulárního výrazu,
#:   mixed   - True = slovo je úsek latinky i písma jazyka a hlásí se smíšené písmo;
#:             False = režim jen latinky: slovo je úsek latinky, smíšené písmo se nehledá,
#:   allow   - povolená slova (malými písmeny), která smí zůstat latinkou, i když v msgid
#:             nejsou; položka s jiným znakem než písmenem je spojení slov, které se z textu
#:             vypustí celé. U každé položky musí být důvod; doplňovat jen s důvodem.
SCRIPTS = {
    'uk': {
        'script': 'Cyrillic',
        'letters': 'Ѐ-ӿ',
        'mixed': True,
        'allow': {
            'watch': 'name of the Watch window; the catalog keeps it untranslated',
            'bp': 'singular of the abbreviation BPs used in msgid',
            'rom': 'singular of the abbreviation ROMs used in msgid',
            'n': 'N-му (Nth) - the letter N stays, only the ordinal suffix is Ukrainian',
            'hz': 'unit hertz',
            'head': 'git term (detached HEAD)',
            'h': 'hexadecimal suffix after a number (%02Xh)',
        },
    },
    'ja': {
        'script': 'Japanese',
        # hiragana, katakana, CJK ideogramy (i rozšíření A), katakana poloviční šířky
        'letters': '぀-ヿ㐀-䶿一-鿿ｦ-ﾟ',
        'mixed': False,
        'allow': {
            'tick': 'singular of ticks used in msgid (unit of the emulator clock)',
            'h': 'hexadecimal suffix after a number (%06Xh)',
            'rom': 'singular of the abbreviation ROMs used in msgid',
            'bp': 'singular of the abbreviation BPs used in msgid',
            'head': 'git term (detached HEAD)',
            'gnd': 'abbreviation of ground (msgid says grounded)',
            'hz': 'unit hertz (in msgid %dHz the format joins it into one word)',
            'n': 'N番目 (Nth) - the letter N stays, only the ordinal is Japanese',
            'im': 'Z80 interrupt mode in field names such as IM2 vector (the help msgid says Vector)',
            'mz': 'Sharp MZ, name of the computer family (credits split into lines differently from msgid)',
            "sharp's men": 'name quoted in the credits; the Japanese sentence splits the credit lines'
                           ' differently from msgid',
        },
    },
}


def _cfg(lang):
    """Odvozené nastavení jazyka.

    @param lang Kód jazyka z SCRIPTS.
    @return (slovo, písmo jazyka, povolená slova, povolená spojení): dva regulární výrazy
            (slovo podle režimu jazyka, jedno písmeno písma jazyka), množina povolených
            slov a seznam povolených spojení slov (malými písmeny).
    @pre lang je klíč SCRIPTS.
    """
    cfg = SCRIPTS[lang]
    word = re.compile('[A-Za-z%s]+' % cfg['letters']) if cfg['mixed'] else LATIN_WORD
    native = re.compile('[%s]' % cfg['letters'])
    words = set(a for a in cfg['allow'] if a.isalpha())
    phrases = [a for a in cfg['allow'] if not a.isalpha()]
    return word, native, words, phrases


def _clean(msgid, text, phrases):
    """Text překladu bez escape sekvencí, formátů, části ImGui ID za `##` a povolených spojení."""
    if '##' in msgid:
        text = text.split('##', 1)[0]
    text = FMT.sub(' ', ESC.sub(' ', text))
    for p in phrases:
        text = re.sub(re.escape(p), ' ', text, flags=re.IGNORECASE)
    return text


def check_entry(lang, msgid, msgstr):
    """Najde vadná slova jednoho překladu.

    @param lang   Kód jazyka z SCRIPTS.
    @param msgid  msgid v podobě z .po.
    @param msgstr Jeden překlad v podobě z .po.
    @return Seznam nálezů (řetězce 'mixed:<slovo>' nebo 'latin:<slovo>') v pořadí výskytu, bez opakování.
            'mixed:' jen u jazyka s mixed = True.
    @pre lang je klíč SCRIPTS.
    """
    word, native, allow, phrases = _cfg(lang)
    ok = set(w.lower() for w in word.findall(ESC.sub(' ', msgid))) | allow
    found = []
    for w in word.findall(_clean(msgid, msgstr, phrases)):
        has_lat = LATIN.search(w) is not None
        if has_lat and native.search(w):
            f = 'mixed:' + w
        elif has_lat and w.lower() not in ok:
            f = 'latin:' + w
        else:
            continue
        if f not in found:
            found.append(f)
    return found


def check_catalogs(locale_dir):
    """Projde katalogy všech nastavených jazyků.

    @param locale_dir Adresář se šablonami .pot a podadresáři jazyků.
    @return (nálezy, chyby): nálezy = seznam (jazyk, doména, řádek, msgid, [nálezy]),
            chyby = seznam textů o chybějících souborech.
    """
    findings, errors = [], []
    doms = i18n_po.domains(locale_dir)
    if not doms:
        errors.append('no .pot templates in %s' % locale_dir)
    for lang in sorted(SCRIPTS):
        for dom in doms:
            path = i18n_po.catalog_path(locale_dir, lang, dom)
            if not os.path.isfile(path):
                errors.append('missing catalog %s' % path)
                continue
            for e in i18n_po.parse(path):
                if e.obsolete or e.msgid == '':
                    continue
                flags = []
                for s in e.msgstrs:
                    if s:
                        for f in check_entry(lang, e.msgid, s):
                            if f not in flags:
                                flags.append(f)
                if flags:
                    findings.append((lang, dom, e.line, e.msgid, flags))
    return findings, errors


def self_test():
    """Ověří, že kontrola zachytí vložené vady a nehlásí povolené případy.

    @return 0 = všechny případy prošly, 1 = některý případ selhal (vypíše se).
    """
    cases = [
        # (jazyk, msgid, msgstr, očekávané nálezy)
        ('uk', 'Map', 'Мапa', ['mixed:Мапa']),                       # latinské a v cyrilici
        ('uk', 'Only', 'тiльки', ['mixed:тiльки']),                  # latinské i
        ('uk', 'Pattern', 'vzor', ['latin:vzor']),                   # české slovo
        ('uk', 'Reset', 'Скинути', []),
        ('uk', 'Open ROM file', 'Відкрити файл ROM', []),            # slovo z msgid
        ('uk', 'ROMs', 'Немає rom', []),                             # povolené slovo
        ('uk', 'Value %02X', 'Значення %02Xh', []),                  # formát a přípona h
        ('uk', 'Line\\nnext', 'Рядок\\nнаступний', []),             # escape \n není slovo "n..."
        ('uk', 'Save##id', 'Зберегти', []),
        ('uk', 'Save##id', 'Зберегти##id', []),                      # ID za ## se nekontroluje
        ('uk', 'Value', 'Значення latin', ['latin:latin']),
        # japonština, režim jen latinky
        ('ja', 'Open ROM file', 'ROMファイルを開く', []),             # latinka u kany není smíšené písmo
        ('ja', 'Reset', 'Vynulovatリセット', ['latin:Vynulovat']),   # české slovo bez mezery u kany
        ('ja', 'Continue', '[Reinicializovat] は続行', ['latin:Reinicializovat']),
        ('ja', 'Last event (ticks)', '最終イベント (tick)', []),       # povolené slovo
        ('ja', 'Code %02X', 'コード %02Xh', []),                      # formát a přípona h
        ('ja', 'secrets', '多くの\\"Sharp\'s Men\\"に感謝', []),     # povolené spojení slov
        ('ja', 'Value', '値 men', ['latin:men']),                    # slovo ze spojení samo povolené není
        ('ja', 'Save##id', '保存##id', []),
    ]
    bad = 0
    for lang, mid, s, want in cases:
        got = check_entry(lang, mid, s)
        if got != want:
            print('SELF-TEST FAIL: [%s] msgid %r msgstr %r: expected %r, got %r' % (lang, mid, s, want, got))
            bad += 1
    print('self-test: %d cases, %d failed' % (len(cases), bad))
    return 1 if bad else 0


def main(argv):
    """Vstupní bod; viz docstring modulu."""
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    if len(argv) > 2 or (len(argv) == 2 and argv[1] in ('-h', '--help')):
        print('usage: check_i18n_script.py [<locale dir>] | --self-test')
        return 2
    if len(argv) == 2 and argv[1] == '--self-test':
        return self_test()
    locale_dir = argv[1] if len(argv) == 2 else 'src/locale'
    print('=== i18n: script of translations (%s) ===' % ', '.join(
        '%s = %s%s' % (k, v['script'], '' if v['mixed'] else ', Latin words only')
        for k, v in sorted(SCRIPTS.items())))
    findings, errors = check_catalogs(locale_dir)
    for err in errors:
        print('ERROR: ' + err)
    for lang, dom, line, msgid, flags in findings:
        print('  %s/%s.po:%d: %s  [msgid "%s"]' % (lang, dom, line, ' '.join(flags), msgid[:80]))
    if errors:
        return 2
    if findings:
        print('FAIL: %d entries contain Latin words not present in msgid or words of mixed script' % len(findings))
        print('      (mixed: Latin and native letters in one word; latin: a Latin word that is not in msgid')
        print('       nor in the allowed list of the language in tools/check_i18n_script.py)')
        return 1
    print('PASS: no Latin words outside msgid and no mixed-script words')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
