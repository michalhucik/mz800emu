# Plotter MZ-1P16 - uživatelská dokumentace

Emulátory MZ-800 a MZ-1500 emulují čtyřbarevný perový plotter Sharp
MZ-1P16 na rozhraní tiskárny (Z80 PIO). Plotter má vlastní
mikrokontrolér, který emulátor provozuje spolu se strojem; program do
něj tiskne stejně jako na skutečném počítači. Emulátor MZ-700 plotter
nemá.

## Připojení plotteru

Výchozí stav je plotter odpojený. V okně emulátoru je připojením okno
plotteru: plotter je připojený, dokud je jeho okno otevřené, a odpojený,
když je zavřené.

- **HW & Devices > Printer > Plotter MZ-1P16 connected** okno otevře (a tím
  plotter připojí); tatáž položka ho zase zavře. Okno otevře i **Open
  plotter window** v téže nabídce.
- Zavření okna (křížkem nebo Esc) plotter odpojí. Kresba na papíře
  zůstane a po příštím otevření okna je tam znovu.
- Volba příkazové řádky `--mz1p16` a nastavení `active = 1` v sekci
  `[MZ1P16]` souboru INI plotter při startu připojí a jeho okno rovnou
  otevřou. Nastavení se při ukončení ukládá, takže okno plotteru, které
  bylo otevřené, je po příštím startu otevřené znovu.

Po připojení plotteru se standard tiskárny přepne na MZ a dokud je
plotter připojený, nejde změnit (**Printer Standard:** v nabídce
Printer). Záznam výstupu tiskárny do souboru funguje současně.

Při záznamu nebo přehrávání vstupů emulátor připojení i odpojení plotteru
odmítne (řekne to okno zpráv); okno pak zůstane, jak je, a jeho stavový
řádek ukazuje skutečný stav.

V režimu `--headless` okna nejsou: plotter je připojený, když to při
startu řekne volba nebo nastavení INI, a připojený zůstane.

## Okno

### Lišta

| Prvek | Co dělá |
|-------|---------|
| **Save...** | Uloží kresbu jako obrázek PNG (viz níže). Dokud není nic nakresleno, je zakázané. |
| **Clear paper** | Smaže kresbu a resetuje plotter (vozík se vrátí domů). S kresbou na papíře se nejdřív zeptá (**Clear Paper?**); Esc nebo Cancel kresbu nechají. |
| **Reset** | Tlačítko RESET plotteru: resetuje plotter; kresba na papíře zůstane. |
| **Paper feed** | Tlačítko PAPER FEED plotteru: posunuje papír, dokud je tlačítko stisknuté. Náhled se posouvá s papírem. |
| **Self-test** | Kreslicí self-test plotteru (reset s drženým PAPER FEED): nakreslí znakovou sadu čtyřmi barvami. Self-test předtím kresbu smaže, s kresbou na papíře se proto nejdřív zeptá (**Run Self-test?**); Esc nebo Cancel kresbu nechají. |
| **Zoom** | Měřítko náhledu v pixelech na krok motoru při měřítku UI 100 % (0,10 až 3,00, výchozí 1,50; dvojklik na posuvník vrátí 1,50). Náhled se zvětšuje s měřítkem UI jako zbytek okna. |
| **Show carriage** | Ukazuje polohu vozíku na papíře, když je plotter připojený: plná červená značka se spuštěným perem, dutá modrá se zvednutým. |

Clear paper, Reset, Paper feed a Self-test se odmítnou během záznamu
nebo přehrávání vstupů (Replay).

### Papír

Papír má pevnou šířku danou dojezdem vozíku (554 kroků motoru) a roste
dolů jako role, jak plotter kreslí nebo posouvá papír. Když je okno
širší než papír, leží papír uprostřed. Prázdný papír ukáže jen začátek
role a pod ním, co dělat. Náhled kreslí jen tu část papíru, která je
v okně vidět.

Plotter drží nejvýš 131072 tahů; další tahy se zahodí a stavový řádek
ukáže kolik (dropped N).

### Stavový řádek

Vlevo kontrolka a **Connected** (zelená, když plotter nepracuje,
jantarová, když pracuje); 5 sekund po uložení je tam místo toho výsledek.
**Not connected** s dutým kroužkem je vidět jen na okamžik po otevření
okna, nebo když emulátor připojení odmítl (běží záznam nebo přehrávání vstupů).
Vpravo:
poloha vozíku **X** a **Y** v krocích motoru, barva pera se vzorkem,
**Pen up** nebo **Pen down**, **Busy** nebo **Idle** (signál BUSY, který
plotter hlásí počítači) a počet tahů **Strokes**.

### Klávesy

| Klávesa | Co dělá |
|---------|---------|
| `Esc` | Zavře okno (ne při otevřeném dialogu a ne při psaní hodnoty do pole Zoom). Zavření okna plotter odpojí. |

Globální klávesové zkratky emulátoru fungují v okně stejně jako
v ostatních oknech nástrojů.

## Uložení kresby do PNG

**Save...** otevře souborový dialog (výchozí jméno `plotter.png`, složka
naposledy použitá pro výstup plotteru). Když soubor existuje, dialog se
před přepsáním zeptá. Obrázek obsahuje jen pokreslenou plochu (ne celou
šířku papíru), 3 pixely na krok motoru, s okrajem 12 pixelů na světle
šedém pozadí.

Výsledek okno ohlásí: **Saved to <soubor>** ve stavovém řádku, nebo
dialog **Save Failed** s příčinou (nic není nakresleno, obrázek PNG nejde
vytvořit, soubor nejde otevřít, zápis nebo zavření souboru selhalo),
souborem a systémovou chybou.

## Nastavení

| Sekce INI | Klíč | Význam |
|-----------|------|--------|
| `[MZ1P16]` | `active` | Plotter je při startu připojený (1) nebo odpojený (0). |
| `[PLOTTER_UI]` | `zoom` | Zoom náhledu, 0,1 až 3,0 (výchozí 1,5). |
| `[PLOTTER_UI]` | `show_carriage` | Show carriage, 1 = zapnuto (výchozí), 0 = vypnuto. |
