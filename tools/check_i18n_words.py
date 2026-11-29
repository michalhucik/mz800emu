#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Kontrola typických vad slov v překladech jazyků s latinkou (`make test-i18n-words`).

Pro každý nastavený jazyk (slovník RULES) projde msgstr všech domén (šablony
`<locale>/*.pot`, tedy mz800emu, mz700emu, mz1500emu) a podle pravidel
jazyka ohlásí:

- **polština (`czech`)**: české slovo nebo tvar, který polština nemá (seznam
  `CZECH_IN_PL`, např. "pouze", "nebo", "když" i polonizované "kdyż", "prziklad",
  "udalosti"), pokud není v msgid ani v povolených slovech jazyka. Zachytí
  zbytky česko-polských textů, které vznikly úpravou českého překladu (S24, S25
  jich našly v polském katalogu přes 160). Seznam nepokrývá celou češtinu - jen
  slova, která se v takových textech opakovala, a běžná česká spojení; zkomolená
  slova bez českého protějšku nezachytí;
- **polština (`nodiac`)**: polské slovo napsané bez diakritiky (seznam
  `PL_WITHOUT_DIACRITICS`, např. "mozna", "sie", "blad", "pamieci", "wlacz"),
  pokud není v msgid ani v povolených slovech jazyka. V seznamu jsou jen tvary,
  které bez diakritiky polsky neexistují; tvary platné v obou podobách ("maska"
  i "maską", "pokaz" i "pokaż", "kategorie" i "kategorię", "nowa" i "nową")
  kontrola nerozliší a neohlásí (S26 našel v katalogu 112 textů bez diakritiky,
  z toho 2 jen s takovými tvary: "Z maska", "Pokaz");
- **italština (`accent`)**: samohláska s apostrofem na konci slova místo
  samohlásky s přízvukem ("e'" místo "è", "modalita'" místo "modalità",
  "piu'" místo "più"). Elize (`l'emulatore`, `dell'impostazione`) se neohlašují
  (za apostrofem je písmeno); apostrof, který uzavírá citaci otevřenou
  apostrofem (`'Nessuno'`, `('return divergenti')`, `'%s'`), také ne. Povolená
  slova jazyka (zkrácené `po'` = poco) mají uvedený důvod.

Z msgstr se před kontrolou vypouští escape sekvence (`\\n`, `\\t`, `\\"`, `\\\\`),
formátové specifikátory printf a u msgid s `##` (ImGui ID) část od `##`.
Zastaralé záznamy a záznamy bez překladu se přeskakují; fuzzy záznamy se
kontrolují.

Použití:
    python3 tools/check_i18n_words.py [<adresář locale>]   (výchozí src/locale)
    python3 tools/check_i18n_words.py --self-test

Návratový kód: 0 = bez nálezu, 1 = nález (vypíše se), 2 = chybné volání nebo
chybějící katalog. Výpis je anglicky (texty nástrojů), komentáře česky.

Licence: GPLv3
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import i18n_po  # noqa: E402

#: Slovo: souvislý úsek písmen (číslice a podtržítko slovo dělí).
WORD = re.compile(r"[^\W\d_]+")
#: Escape sekvence v řetězci .po.
ESC = re.compile(r'\\[ntr"\\]')
#: Formátový specifikátor printf (bez %%, to slovo netvoří).
FMT = re.compile(r'%[-+ #0-9.]*(?:hh|h|ll|l|z|j|t)?[diouxXsScfFeEgGp]')
#: Samohlásky, za kterými apostrof na konci slova znamená chybějící přízvuk (italština).
VOWELS = 'aeiouAEIOU'

#: České slovo nebo tvar, který polština nemá (malými písmeny). Polonizované podoby
#: (rz místo ř, cz místo č, sz místo š, ż místo ž, bez čárek) jsou uvedené zvlášť,
#: protože tak vypadaly skutečné vady katalogu. Slova, která polština má ("je", "ze",
#: "to", "ma", "jak", "tak", "u", "byt", "musi", "stale", "nieco", "ukazuje", "sama"),
#: v seznamu záměrně nejsou; doplňovat jen slova, která polsky neexistují.
CZECH_IN_PL = frozenset('''
    v pouze nebo pokud podle když kdyż kdyz který ktery která které kterykoliv jsou nejsou
    není neni lze tento tyto této teto bylo byla byly nebyl mohou může muze mużete místo misto
    vždy vżdy vzdy událost události udalost udalosti příklad příklady prziklad prziklady priklad
    přes przes při przi pro nastavení nastaveni nastavit nastavi zobrazit zobrazí zobrazi
    zobrazení zobrazeni otevřít otevrzit otevřete otevrzete přidat przidat przida odebrat smazat
    vymazat nahradit hodnoty hodnota název nazev názvu nazvu důvod duvod první prvni prvnim
    poslední posledni posledniho celkový celkovy volání volani chování chovani vlastní vlastni
    cíl cil cile cili cilove cilovou ohledu ohledem hodně hodne také kolik další dalszi součet
    souczet tabulky tabulce tabulka závorky zavorky závorkami zavorkami mezera oddělovač
    oddelovacz výraz vyraz podvýraz podvyraz výsledkem vysledkem stavy časování czasovani
    přerušení przeruszeni povolení povoleni povoleno povolený povoleny spustí spusti spouští
    spouszti spuštění spuszteni změny zmeny změna zmena velkými velkymi písmeny pismeny
    klíčové kliczove slovo výše vysze nikoli ještě jeste již protože tedy zde jejich něco neco
    bude chcete přímý przimy vola dela
'''.split())

#: Polské slovo napsané bez diakritiky (malými písmeny), které v této podobě polsky
#: neexistuje: "mozna" (można), "sie" (się), "blad" (błąd), "wlaczone" (włączone).
#: Tvary platné i bez diakritiky ("maska" / "maską", "pokaz" / "pokaż", "kategorie"
#: / "kategorię", "ta" / "tą", "te" / "tę", "ze" / "że", "tez" / "też") v seznamu
#: záměrně nejsou - kontrola je nerozliší. Seznam obsahuje tvary nalezené v katalogu
#: (S26) a běžná slova rozhraní, která diakritiku mít musí.
PL_WITHOUT_DIACRITICS = frozenset('''
    sie mozna moze jesli wiecej juz bedzie takze ktory ktora ktore ktorego ktorej ktorych
    zostal zostala zostalo zostaly blad bledu bledy powiodl powiodla powiodlo
    wlacz wlaczony wlaczona wlaczone wylacz wylaczony wylaczona wylaczone
    przelacz przelacza przelacznik przelaczony przelaczyc polaczone polaczenie odlaczony
    pamiec pamieci wartosc wartosci dlugosc dlugosci dlugi zawartosc zawartosci
    czestotliwosc czestotliwosci biezacy biezaca biezace biezacego biezacej biezacym
    wedlug nastepny nastepna nastepne nastepnego nastepnej poczatek poczatku koncu
    podswietl podswietlenia podswietlenie wypelnij wypelnianie wypelnienie
    otworz otworzyc wyswietl wyswietlania wyswietlanie uzytkownik uzytkownika
    zrodlo zrodla zrodlowy zrodlowego roznica roznice roznic slowo duzo malo skrot
    wejscie wejsciowy wyjscie wyjsciowy sprzetowy sprzetowo lancuch lancuchu kanal cien
    obrot powrot gorny goracy dostepny dostepne dostepnego dostepow niedostepny
    niedostepne nieprawidlowy nieprawidlowe nieprawidlowa nieobslugiwany sprawdz wyczysc
    odrzuc ponow przechwyc migawke kolumne etykiete zamrozone zamrozonych zamrozenie
    zatrzasniety wcisniety zawierajacy uwzgledniajac narastajace pozostaja zwracaja
    zwrocil zakonczyl zaladowana tozsamosciowego probkowana prostokatna przewinac
    przepuscic nakladki sprzezenie skladni wyrazenie domyslnie bezpieczenstwa cofniecia
    przyklad adresow bajtow bitow blokow bankow glifow kolorow plikow portow regionow
    rejestrow sektorow znakow
'''.split())

#: Nastavení jazyků: kód jazyka -> slovník
#:   rules - pravidla v pořadí výpisu nálezů:
#:           'czech' = česká slova (CZECH_IN_PL) mimo msgid;
#:           'nodiac' = polská slova bez diakritiky (PL_WITHOUT_DIACRITICS) mimo msgid;
#:           'accent' = samohláska s apostrofem na konci slova (italština),
#:   name  - popis pravidel do výpisu,
#:   allow - povolená slova (malými písmeny, u 'accent' včetně apostrofu), která se
#:           neohlašují (platí pro všechna pravidla jazyka). U každé položky musí být
#:           důvod; doplňovat jen s důvodem.
RULES = {
    'pl': {
        'rules': ('czech', 'nodiac'),
        'name': 'Czech words, words without diacritics',
        'allow': {},
    },
    'it': {
        'rules': ('accent',),
        'name': "apostrophe instead of an accent",
        'allow': {
            "po'": "apocope of poco (un po'), correctly written with an apostrophe",
        },
    },
}


def _clean(msgid, text):
    """Text překladu bez escape sekvencí, formátů a části ImGui ID za `##`."""
    if '##' in msgid:
        text = text.split('##', 1)[0]
    return FMT.sub(' ', ESC.sub(' ', text))


def _listed(msgid, text, allow, words, tag):
    """Slova ze seznamu `words` v textu, která nejsou v msgid ani v allow.

    @param msgid Původní msgid (slova z něj se neohlašují - názvy, citace angličtiny).
    @param text  Vyčištěný text překladu (viz _clean).
    @param allow Povolená slova jazyka (malými písmeny).
    @param words Množina hledaných slov (malými písmeny).
    @param tag   Předpona nálezu ('czech', 'nodiac').
    @return Seznam nálezů '<tag>:<slovo>' v pořadí výskytu, bez opakování.
    """
    ok = set(w.lower() for w in WORD.findall(ESC.sub(' ', msgid))) | set(allow)
    found = []
    for w in WORD.findall(text):
        lw = w.lower()
        if lw in words and lw not in ok:
            f = tag + ':' + w
            if f not in found:
                found.append(f)
    return found


def _accent(text, allow):
    """Slova se samohláskou a apostrofem na konci (mimo elize, citace a allow)."""
    found = []
    quote = False   # je otevřená citace apostrofem
    n = len(text)
    for i, ch in enumerate(text):
        if ch != "'":
            continue
        prev = text[i - 1] if i > 0 else ' '
        nxt = text[i + 1] if i + 1 < n else ' '
        if prev.isalpha() and nxt.isalpha():
            continue                            # elize: l'emulatore
        if not prev.isalnum() and not nxt.isspace():
            quote = True                        # otevírací apostrof citace: 'Nessuno', '%s'
            continue
        if quote:
            quote = False                       # zavírací apostrof citace
            continue
        if prev in VOWELS:
            j = i
            while j > 0 and text[j - 1].isalpha():
                j -= 1
            word = text[j:i + 1]
            if word.lower() not in allow:
                f = 'accent:' + word
                if f not in found:
                    found.append(f)
    return found


def check_entry(lang, msgid, msgstr):
    """Najde vadná slova jednoho překladu.

    @param lang   Kód jazyka z RULES.
    @param msgid  msgid v podobě z .po.
    @param msgstr Jeden překlad v podobě z .po.
    @return Seznam nálezů ('czech:<slovo>', 'nodiac:<slovo>' nebo 'accent:<slovo>'):
            pravidla v pořadí RULES[lang]['rules'], v rámci pravidla v pořadí výskytu,
            bez opakování.
    @pre lang je klíč RULES.
    """
    cfg = RULES[lang]
    text = _clean(msgid, msgstr)
    found = []
    for rule in cfg['rules']:
        if rule == 'czech':
            found += _listed(msgid, text, cfg['allow'], CZECH_IN_PL, 'czech')
        elif rule == 'nodiac':
            found += _listed(msgid, text, cfg['allow'], PL_WITHOUT_DIACRITICS, 'nodiac')
        else:
            found += _accent(text, cfg['allow'])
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
    for lang in sorted(RULES):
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
        # polština: skutečné vady z katalogu před S25
        ('pl', 'Example: x', 'Prziklad: x', ['czech:Prziklad']),
        ('pl', 'Events to write:', 'Udalosti k zapisu:', ['czech:Udalosti']),
        ('pl', 'BP fires only when CPU dispatches', 'BP se wyzwoli pouze, kdyż CPU dispatchuje',
         ['czech:pouze', 'czech:kdyż']),
        ('pl', 'Default for Sharp MZ', 'Domyślny pro Sharp MZ', ['czech:pro']),
        ('pl', 'File records:', 'Wpisu v pliku:', ['czech:v']),
        ('pl', 'Remove all bookmarks', 'Usuń wszystkie zakładki (wymaga potwierdzenia).', []),
        ('pl', 'Jump to next bookmark', 'Przejdź do następnej zakładki jako pierwszej', []),  # jako, je: polsky
        ('pl', 'Version v%d', 'Wersja v%d', []),                    # slovo z msgid
        ('pl', 'Line\\nnext', 'Wiersz\\nnastępny', []),            # escape \n není slovo "nnastępny"
        ('pl', 'Save##pro', 'Zapisz##pro', []),                     # ID za ## se nekontroluje
        # polština bez diakritiky: skutečné vady z katalogu před S26
        ('pl', 'Cannot open file for reading', 'Nie mozna otworzyc pliku do odczytu',
         ['nodiac:mozna', 'nodiac:otworzyc']),
        ('pl', 'Fill failed: no backend', 'Wypelnianie nie powiodlo sie: brak backendu',
         ['nodiac:Wypelnianie', 'nodiac:powiodlo', 'nodiac:sie']),
        ('pl', 'Error: %s', 'Blad: %s', ['nodiac:Blad']),
        ('pl', 'BP fires only', 'Blad pouze', ['czech:pouze', 'nodiac:Blad']),  # obě pravidla
        ('pl', 'Show or hide ASCII decoded column', 'Pokaż lub ukryj zdekodowaną kolumnę ASCII', []),
        ('pl', 'Masked (AA ?? BB)', 'Z maska (AA ?? BB)', []),      # "maska" je platný tvar
        ('pl', 'Sie mode', 'Tryb Sie', []),                         # slovo z msgid
        # italština
        ('it', 'not MZ-1500', "l'emulatore non e' MZ-1500", ["accent:e'"]),
        ('it', 'Mode: %s', "Modalita': %s", ["accent:Modalita'"]),
        ('it', 'more than one', "conferma se piu' di uno", ["accent:piu'"]),
        ('it', 'not MZ-1500', "l'emulatore non è MZ-1500", []),    # elize
        ('it', 'a little more', "un po' di più", []),               # povolené slovo
        ('it', "'None' disables", "\\n'Nessuno' disabilita", []),   # citace za escape \n
        ('it', 'divergent returns', "('return divergenti')", []),   # citace v závorce
        ('it', "to '%s' mode", "alla modalità '%s' chiuderà", []),  # citace formátu
        ('it', "Save##x", "Salva##modalita'", []),                  # ID za ## se nekontroluje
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
        print('usage: check_i18n_words.py [<locale dir>] | --self-test')
        return 2
    if len(argv) == 2 and argv[1] == '--self-test':
        return self_test()
    locale_dir = argv[1] if len(argv) == 2 else 'src/locale'
    print('=== i18n: words of translations (%s) ===' % ', '.join(
        '%s = %s' % (k, v['name']) for k, v in sorted(RULES.items())))
    findings, errors = check_catalogs(locale_dir)
    for err in errors:
        print('ERROR: ' + err)
    for lang, dom, line, msgid, flags in findings:
        print('  %s/%s.po:%d: %s  [msgid "%s"]' % (lang, dom, line, ' '.join(flags), msgid[:80]))
    if errors:
        return 2
    if findings:
        print('FAIL: %d entries contain Czech words or words without diacritics (pl) or an apostrophe '
              'instead of an accent (it)' % len(findings))
        print('      (czech: a Czech word that Polish does not have and that is not in msgid;')
        print('       nodiac: a Polish word written without diacritics, e.g. mozna for można;')
        print("       accent: a vowel with an apostrophe at the end of a word, e.g. e' for è;")
        print('       lists of words and allowed words are in tools/check_i18n_words.py)')
        return 1
    print('PASS: no Czech words and no words without diacritics in Polish, '
          'no apostrophes instead of accents in Italian')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
