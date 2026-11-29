# -*- coding: utf-8 -*-
"""Minimální čtení katalogů gettext (.po) pro kontroly `make test-i18n` (bez externích knihoven).

Modul sdílejí kontroly `tools/check_i18n_script.py` a `tools/check_i18n_cited.py`.
Řetězce se vrací v podobě, v jaké jsou zapsané v souboru (escape sekvence
jako `\\n` a `\\"` zůstávají nerozvinuté, víceřádkové řetězce jsou spojené).

Licence: GPLv3
"""
import glob
import io
import os
import re

#: Jeden řetězec v uvozovkách na řádku .po (s escape sekvencemi uvnitř).
_STR = re.compile(r'"((?:[^"\\]|\\.)*)"')


class PoEntry(object):
    """Jeden záznam katalogu.

    Atributy:
        ctxt     - msgctxt, nebo None, když záznam kontext nemá.
        msgid    - msgid (u množného čísla msgid jednotného čísla).
        msgstrs  - seznam překladů: [msgstr], u množného čísla msgstr[0..n].
        fuzzy    - True = záznam má příznak fuzzy (msgfmt ho do .mo nedá).
        obsolete - True = zastaralý záznam (#~), v programu se nepoužije.
        plural   - True = záznam s msgid_plural.
        line     - číslo řádku (od 1), kde blok záznamu začíná.

    Invarianty: msgid není None; msgstrs má aspoň jeden prvek (může být prázdný řetězec).
    """

    __slots__ = ('ctxt', 'msgid', 'msgstrs', 'fuzzy', 'obsolete', 'plural', 'line')

    def __init__(self, line):
        self.ctxt = None
        self.msgid = None
        self.msgstrs = []
        self.fuzzy = False
        self.obsolete = False
        self.plural = False
        self.line = line

    @property
    def msgstr(self):
        """První (u jednotného čísla jediný) překlad."""
        return self.msgstrs[0] if self.msgstrs else ''

    def translated(self):
        """True = záznam se do .mo dostane s překladem (není fuzzy, zastaralý ani prázdný)."""
        return (not self.fuzzy) and (not self.obsolete) and any(self.msgstrs)

    def effective(self):
        """Text, který uživatel uvidí: překlad, nebo msgid, když překlad v .mo nebude."""
        return self.msgstr if self.translated() else self.msgid


def parse(path):
    """Načte katalog .po.

    @param path Cesta k souboru v kódování UTF-8.
    @return Seznam PoEntry v pořadí souboru (včetně hlavičky s prázdným msgid
            a zastaralých záznamů; filtrovat musí volající).
    @exception OSError Soubor nejde otevřít; UnicodeDecodeError, když není v UTF-8.
    """
    text = io.open(path, encoding='utf-8').read()
    ents = []
    cur = None       # rozpracovaný záznam
    field = None     # 'ctxt', 'msgid', 'plural_id', ('str', index), nebo None
    for no, raw in enumerate(text.split('\n'), 1):
        s = raw.rstrip('\r')
        if s.strip() == '':
            if cur is not None and cur.msgid is not None:
                ents.append(cur)
            cur, field = None, None
            continue
        if cur is None:
            cur = PoEntry(no)
        if s.startswith('#~'):
            cur.obsolete = True
            s = s[2:].lstrip()
            if not s or s.startswith('#'):
                continue
        elif s.startswith('#,'):
            if 'fuzzy' in [f.strip() for f in s[2:].split(',')]:
                cur.fuzzy = True
            continue
        elif s.startswith('#'):
            continue
        val = ''.join(_STR.findall(s))
        if s.startswith('msgctxt '):
            field = 'ctxt'
            cur.ctxt = val
        elif s.startswith('msgid_plural '):
            field = 'plural_id'
            cur.plural = True
        elif s.startswith('msgid '):
            field = 'msgid'
            cur.msgid = val
        elif s.startswith('msgstr['):
            field = ('str', len(cur.msgstrs))
            cur.msgstrs.append(val)
        elif s.startswith('msgstr '):
            field = ('str', 0)
            cur.msgstrs = [val]
        elif s.startswith('"') and field is not None:
            if field == 'ctxt':
                cur.ctxt += val
            elif field == 'msgid':
                cur.msgid += val
            elif isinstance(field, tuple):
                cur.msgstrs[field[1]] += val
    if cur is not None and cur.msgid is not None:
        ents.append(cur)
    for e in ents:
        if not e.msgstrs:
            e.msgstrs = ['']
    return ents


def domains(locale_dir):
    """Domény katalogů podle šablon `<locale_dir>/*.pot` (např. mz800emu, mz700emu, mz1500emu).

    @return Seřazený seznam jmen domén; prázdný, když žádná šablona není.
    """
    return sorted(os.path.splitext(os.path.basename(p))[0] for p in glob.glob(os.path.join(locale_dir, '*.pot')))


def languages(locale_dir):
    """Jazyky s adresářem `<locale_dir>/<jazyk>/LC_MESSAGES`.

    @return Seřazený seznam kódů jazyků.
    """
    out = []
    for p in glob.glob(os.path.join(locale_dir, '*', 'LC_MESSAGES')):
        if os.path.isdir(p):
            out.append(os.path.basename(os.path.dirname(p)))
    return sorted(out)


def catalog_path(locale_dir, lang, domain):
    """Cesta ke katalogu jazyka a domény (`<locale_dir>/<jazyk>/LC_MESSAGES/<doména>.po`)."""
    return os.path.join(locale_dir, lang, 'LC_MESSAGES', domain + '.po')
