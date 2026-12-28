<!--
Šablona poznámek k vydání na GitHubu (repozitář michalhucik/mz800emu).

Postup:
1. Zkopíruj šablonu do devdoc/release-notes/release-notes-vX.Y.Z.md.
2. Nahraď X.Y.Z novou verzí a PREV předchozí vydanou verzí.
3. Podklad je přírůstek anglického Changelogu:
   git diff -U0 vPREV vX.Y.Z -- docs/en/Changelog.txt
4. Vyplň části ve složených závorkách, nehodící se sekce vynech.
5. Smaž všechny tyto komentáře. Kontrola, že nic nezbylo (nesmí nic vypsat):
   grep -nE '<!--|-->|\{|X\.Y\.Z|PREV' devdoc/release-notes/release-notes-vX.Y.Z.md
6. Vydání (tag vX.Y.Z vznikne na GitHubu z větve main):
   gh release create vX.Y.Z mz800emu-vX.Y.Z.rar -R michalhucik/mz800emu
     --target main --title "mz800emu vX.Y.Z (YYYY-MM-DD)"
     --notes-file devdoc/release-notes/release-notes-vX.Y.Z.md

Pravidla:
- Text je anglicky a pro uživatele, ne pro vývojáře. Nadpis vydání se do
  textu nepíše, GitHub ho zobrazuje sám.
- Neuváděj opravy chyb, které vznikly až po vPREV a nikdy nevyšly.
- Čísla a tvrzení "measured on a real machine" ber jen z Changelogu. Co není
  ověřené na skutečném počítači, tak označ.
- Odkazy na dokumentaci vždy na tag vX.Y.Z, ne na main.
- Bez typografických pomlček a uvozovek.
-->
{One paragraph: what kind of release this is compared with PREV and its 4 to 6 main topics.}

## Highlights

<!-- 4 až 10 témat, nejdůležitější první. Každé má krátký úvod nebo odrážky
     a odkaz na dokumentaci, pokud existuje. -->

### {Topic}

- **{Feature}** ({menu path, shortcut}): {what the user can do with it}.

See [{page}.md](https://github.com/michalhucik/mz800emu/blob/vX.Y.Z/docs/en/{page}.md).

### Debugger and tool windows

- {...}

### MCP server

- {New tools and changed behaviour.}

## Emulation accuracy fixes

<!-- Jedna odrážka na čip, zařízení nebo počítač. -->

- **{Z80 / GDG / FDC / MZ-700 / ...}**: {what now behaves like the real machine}.

## Other fixes

<!-- Pády, ztráta dat, dialogy, chyby jen na jedné platformě. -->

- **{Area}**: {what went wrong and what happens now}.

## Changes you should know about when upgrading

<!-- Vše, co změní chování bez zásahu uživatele: výchozí hodnoty, INI,
     formáty souborů, kompatibilita záznamů a snapshotů, MCP, zkratky. -->

- **{Change}**: {what is different from PREV and what to do about it}.

## Full list

The complete list of changes and bug fixes is in the Changelog: [English](https://github.com/michalhucik/mz800emu/blob/vX.Y.Z/docs/en/Changelog.txt), [Czech](https://github.com/michalhucik/mz800emu/blob/vX.Y.Z/docs/cz/Changelog.txt).
