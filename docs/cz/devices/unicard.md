# Karta Unicard - uživatelská dokumentace

Unicard je rozšiřující karta s kartou SD: program na MZ s ní pracuje přes
porty 50h a 51h (soubory, adresáře, hodiny) a karta umí do počítače vložit
obrazy disket, RAM disku a Quick Disku ze své karty SD. Emulátor kartu SD
nahrazuje adresářem na disku počítače.

## Firmware

Emulátor má pro každou verzi firmwaru samostatnou emulaci. Emuluje vydané
verze tak, jak se chovají na skutečné kartě, včetně jejich chyb; co se od
skutečné karty liší, je v oddílu [Rozdíly proti skutečné kartě](#rozdíly-proti-skutečné-kartě).

| Firmware | Stroj | Manažer na SD | Zavedení manažeru |
|----------|-------|---------------|-------------------|
| uc1 (rev.60) | MZ-800 (výchozí) | V2.4 | z Quick Disku (RESET a Q) |
| uc3 (v0.37) | MZ-800 | V2.11b | z Quick Disku (RESET a Q); s ROM diskem ve stavu **Unicard** zavaděčem karty po resetu jako skutečná karta |
| uc3 (v0.26) | MZ-700, MZ-1500 | V2.11b | z Quick Disku (RESET a Q) |

Firmware se volí v menu **HW & Devices > Unicard > Firmware: ...** (na
MZ-700 a MZ-1500 je jen jeden, volba tam není). Přepnutí kartu odpojí
a znovu připojí. V INI je volba v sekci `[UNICARD]`, klíč `firmware`
(`uc1-rev60`, `uc3-0.37`, `uc3-0.26`). Starší INI s klíčem `fw_version`
(0 = uc1, 1 = uc3) se načte dál; na MZ-800 znamená `fw_version = 1`
firmware 0.37.

Firmware uc1 se proti verzi 2.0.7 chová jinak ve třech věcech: příkaz MOUNT
s číslem jednotky nad 7 skončí chybou (dřív karta čekala na další
parametry), rezerva volného místa (oddíl Karta SD) zmenší volné místo
hlášené příkazem GETFREE a ukončí zápis na téměř plný disk dřív a obraz,
který příkaz MOUNT vloží do mechaniky FDD, nezmění nastavení mechaniky
a po odpojení karty se do mechaniky vrátí obraz uživatele (jako u 0.37
a 0.26, viz níže; s Read-only SD zůstanou zápisy programu jen v paměti).
Chování 2.0.7 u rezervy vrátí `sd_min_free_mb = 0`.

Příkazy RTCSETD (60h) a RTCSETT (61h) firmware uc1 do verze 2.0.8 včetně
neznal; nově nastaví datum a čas karty, které pak vrací RTCGETD a RTCGETT.
Mění se jen posun proti hodinám počítače, ten platí do ukončení emulátoru
a ukládá se do snapshotu. Hodnoty karta nekontroluje a jen je sečte: 31. 2.
2021 je 3. 3. 2021, 25 hodin je 1 hodina dalšího dne. Měsíc 0 nebo větší než
13 nemá na kartě daný výsledek, emulátor hodiny nezmění. Příkaz CHDIR uc1
s cestou k souboru nově skončí chybou (do verze 2.0.8 ji přijal).

## Karta SD

Karta SD je adresář, výchozí `SD-mz800`, `SD-mz700` nebo `SD-mz1500` vedle
konfigurace emulátoru (**Set SD Root Directory...**, INI `sd_root`).
**Read-only SD** chrání soubory na kartě SD: zápisové příkazy pak vrátí
chybu ochrany proti zápisu. Jednotky karty (Quick Disk, mechaniky FDD, RAM
disk, viz níže) fungují dál: obraz dostanou jako zapisovatelný, jako na
skutečné kartě, ale zápisy programu zůstanou jen v paměti emulátoru a do
souborů na kartě SD se nedostanou. Výměna strany Quick Disku funguje.
Zapnutí volby platí hned i pro obrazy, které karta vložila dřív: od té chvíle
se do nich nezapisuje. Po vypnutí volby se do obrazů zapisuje až po jejich
dalším vložení (MOUNT, reset MZ, výměna strany, nové připojení karty).
Ochrana se kontroluje při otevření souboru (jako FatFs na kartě): soubor,
který program otevřel pro zápis před zapnutím volby, rozpracované kopírování
(COPY) i stahování z cloudu pokračují až do zavření souboru. Soubor, který
karta měla otevřený a obnoví ho snapshot nebo krok zpět, se s volbou otevře
jen pro čtení. Změna režimu úložiště nebo ochrany proti zápisu v menu
u mechaniky FDD s obrazem karty obraz znovu načte ze souboru (zápisy
programu z paměti se tím zahodí), ochrana Read-only SD pro něj ale platí
dál. Platí dál i po konci přehrání záznamu vstupů.
**Save and switch** (přepnutí mechaniky v režimu discard do jiného režimu
úložiště) obraz karty držený s Read-only SD na kartu SD nezapíše: emulátor
to odmítne se zprávou, i po vypnutí volby.

Emulátor do adresáře `unicard/` na kartě SD instaluje manažer a zavaděč
zvoleného firmwaru. Při připojení karty kontroluje, zda instalace patří
zvolenému firmwaru (**Check runtime version on connect**); když ne, nabídne
**Reinitialize** (soubory manažeru přepíše a kartu připojí), **Continue**
(připojí kartu s instalací, jaká je) nebo **Cancel** (karta zůstane
odpojená). Ručně jde instalace obnovit položkou **Reinitialize Runtime...**. Firmware 0.37 přijme i jiný manažer, pokud
na něj ukazuje `unicard/mzfloader.cfg`; zavaděč `unicard/mzfloader.mzq`
chybět smí, ale zavaděč jiného firmwaru (karta SD připravená pro uc1 nebo
0.26) kontrola nepřijme, protože by ho Quick Disk zavedl.

S firmwarem uc3 (0.37 a 0.26) vidí program jména souborů tak, jak by je
viděl na kartě s FAT: dlouhá jména do 32 znaků v kódování CP852, krátká
jména 8.3 a aliasy `~1`. Soubor, jehož jméno FAT mít nemůže, karta nevidí.
Soubor, jehož dlouhé jméno obsahuje znak mimo CP852 (např. `Ж.txt`), vidí
program jen pod aliasem 8.3 (`_~1.TXT`) a jen přes něj ho otevře, jako na
kartě; na kartě alias vytvořil počítač, který soubor zapsal.
Výpis adresáře má adresáře na začátku, pak soubory podle jména.

**Rezerva volného místa** (`[UNICARD] sd_min_free_mb`, MiB, výchozí 1024,
0 = vypnuto) chrání disk počítače před zaplněním programem na MZ. Platí pro
všechny firmwary:

- zápis, který by soubor zvětšil a sáhl do rezervy, se zkrátí jako na plné
  kartě (zapíše se jen to, co se vejde); zápis za dosavadním koncem souboru
  počítá i s mezerou před ním, a když se nevejde ani ona, nezapíše se nic;
- uc3 (0.37, 0.26): posun za konec souboru otevřeného pro zápis soubor
  prodlouží hned (místo na disku se obsadí), nejvýš po hranici rezervy;
  ukazatel se tam zastaví;
- uc1: zvětšení souboru změnou jeho délky, které by sáhlo do rezervy, se
  odmítne celé (soubor zůstane, jak byl).

Přepis uvnitř souboru, zkracování a mazání fungují dál. Kartě hlášené volné
místo (GETFREE) je místo dostupné emulátoru (na Windows včetně kvót
uživatele) zmenšené o rezervu. Když emulátor volné místo nezjistí, skončí
zápis se zapnutou rezervou chybou disku.

Co rezerva zaručí: emulátor měří volné místo jednou za každých nejvýš
256 KiB růstu souborů, místo, které mezitím obsadí jiné programy, tedy může
rezervu zmenšit nejvýš o tuto hodnotu. Na Windows a Linuxu posun za konec
souboru místo skutečně obsadí; na jiných systémech může vzniknout řídký
soubor, který místo obsadí až zápisem dat.

## Zavedení manažeru

**Všechny firmwary (výchozí):** s připojenou kartou je Quick Disk přepnutý
na zavaděč Unicard (viz [qdisk.md](qdisk.md)) a manažer se zavede klávesou Q
po resetu (s připojeným řadičem FDC IPL nejdřív zkusí disketu, "Make ready FD",
a Q stisknete až v menu). Bez řadiče FDC a bez RAM disku MZ-1R18 čte IPL
ROM Quick Disk hned po resetu a manažer se zavede i bez klávesy. Zavaděč pro Quick Disk (soubor
`unicard/mzfloader.mzq`) má u 0.37 v sobě tentýž krátký zavaděč, který
skutečná karta podává jako RAM disk (`UC3SROM037`): přečte
`unicard/mzfloader.cfg` a zavede program, na který ukazuje.

**0.37 jako skutečná karta:** skutečná karta s firmwarem 0.37 zavede
manažer po resetu sama: ohlásí se jako RAM disk s krátkým zavaděčem a IPL
ROM ho bez klávesy spustí. Emulátor to ve výchozím nastavení nedělá
(záměrná odchylka): karta jen nastavuje média a do zařízení emulátoru
nezasahuje, dokud to uživatel výslovně nezvolí. S kartou se pak po resetu
chová IPL stejně jako bez ní (s výchozím RAM diskem MZ-1R18 bez platného
obsahu vypíše `SRAM: check sum error` a nabídne Quick Disk, kazetu
a monitor) a program z jiného média se zavede jako bez karty. Chování
skutečné karty se zapíná dvěma samostatnými volbami:

- **HW & Devices > ROM Disk > Unicard** (INI `[ROMDISK] state = UNICARD`,
  viz [romdisk.md](romdisk.md)): karta podává zavaděč na portech 0F8h, 0F9h
  (a 0A8h, 0A9h). Jen v tomto stavu karta na tyto porty sahá. Zavádění se
  uplatní při příštím resetu MZ (nebo připojení karty) a jde jen
  s firmwarem 0.37.
- **HW & Devices > Unicard > Hide empty floppy drive A from IPL** (INI
  `[UNICARD] fdc_hide_empty = 1`): IPL ROM nevidí disketovou jednotku, když je
  mechanika A řadiče, který karta spravuje (**Managed FDC**), prázdná nebo
  když je na kartě SD soubor `unicard/fd0disabled.cfg`. Skutečná karta tak IPL
  pošle k RAM disku. Bez volby karta do řadiče FDC emulátoru nezasahuje a IPL
  ukáže Floppy jako bez karty. Volba platí od příštího resetu MZ, jde jen
  s firmwarem 0.37 (u ostatních je zašedlá) a na ROM disku nezávisí.

Aby IPL zavedl manažer z ROM disku sám, nesmí najít řadič disket: buď
zapněte obě volby a nechte mechaniku A prázdnou, nebo odpojte řadič FDC.
Jinak IPL nejdřív zkusí disketu a skončí v menu. S ROM diskem ve stavu
Unicard dále platí:

- karta se jako RAM disk ohlásí, jen když je připojený RAM disk MZ-1R18
  (výchozí nastavení); bez něj se manažer po resetu nezavede a zavede ho
  příkaz `EB` v monitoru;
- Quick Disk zůstává mechanikou MZ-1F11 podle nastavení; zavaděč Unicard
  v něm jde zvolit ručně (**Unicard Boot Loader** v menu Quick Disku);
- obraz Quick Disku karty (`qd.cfg`) mechaniku převezme, nastavení Quick
  Disku v INI se nemění.

Starší INI s volbou **Load manager after reset (SROM)** (`[UNICARD]
boot_srom = 1`) se při startu převede na ROM Disk ve stavu Unicard a zapne
se i skrývání mechaniky A, takže karta zavádí jako dřív. Obě volby jsou ve
snapshotu a v záznamu vstupů; při záznamu a přehrávání je nejde změnit.
Snapshoty a záznamy ze starších verzí běží, jako když vznikly: s firmwarem
0.37 dostanou vždy skrývání mechaniky A (starší verze ho dělaly vždy, bez
ohledu na volbu) a se zapnutým `boot_srom` (u verzí před touto volbou vždy)
i ROM Disk Unicard.

## Jednotky karty (0.37 a 0.26)

Firmware 0.37 a 0.26 při připojení karty vloží obrazy podle souborů
`unicard/*.cfg` na kartě SD a program je může měnit příkazem MOUNT.
Emulátor je vkládá do svých zařízení:

| Jednotka | Soubor | Zařízení emulátoru |
|----------|--------|--------------------|
| 0 až 3 | `fd0.cfg` až `fd3.cfg` | mechaniky řadiče FDC, který karta spravuje (**Managed FDC**, výchozí FDC0) |
| 4 | `ramdisc.cfg` | RAM disk MZ-1R18 (obraz aspoň 64 KB; na MZ-1500 se banka volí portem 0A9h) |
| 5 | `qd.cfg` | Quick Disk (0.37 a 0.26 na MZ-700); na MZ-1500 druhá mechanika Quick Disk na portech 74h až 77h vedle vestavěné; obraz karty se vloží i po každém resetu |
| 6, 7 | `emm.cfg`, `sasi.cfg` | emulátor nemá; MOUNT jen zapíše soubor cfg a ohlásí, zda obraz existuje |

Obraz Quick Disku v `qd.cfg` může být MZQ i QDF (v obou mechanikách, na
MZ-1500 i v druhé). Firmware skutečné karty formát QDF nezná; obraz
QDF je **rozšíření emulátoru**. Karta s ním zachází jako
s MZQ (zápis rovnou do obrazu na kartě SD), emulátor ho čte a zapisuje
jako stopu, viz [qdisk.md](qdisk.md), oddíl Obrazy MZQ a QDF.

Kde karta obraz nemá, zůstane zařízení podle nastavení uživatele.
Druhá mechanika Quick Disk na MZ-1500 patří jen kartě: bez obrazu nebo bez
karty porty 74h až 77h nikdo neobsluhuje, vestavěná mechanika (0F4h až 0F7h)
se nemění. Zápis jde rovnou do obrazu na kartě SD. Druhá mechanika nemá
menu ani okno. Obrazy
karty nemění nastavení v INI. Odpojení karty vrátí zařízením obrazy podle
nastavení (RAM disk karty se předtím zapíše na kartu SD). Když RAM disk karty
zapsat nejde (soubor obrazu je dočasně nedostupný), karta se odpojí hned, ale
RAM disk karty zůstane připojený, dokud se změny nepodaří zapsat; hned potom
se vrátí RAM disk podle nastavení.

Mechaniku, do které karta vložila obraz (nebo kterou vyprázdnila), karta
drží v tom řadiči FDC, kde se to stalo. Změna **Managed FDC** za připojené
karty ji nepřesune: karta ji vrátí až po odpojení nebo když příkazem MOUNT
vloží obraz do nového řadiče. Volba **Read-only SD** i odpojení karty míří
na mechaniky, které karta skutečně drží. Když do takové mechaniky sami
vložíte disketu nebo ji vysunete (menu, zkratka, MCP), mechanika je od té
chvíle vaše: odpojení karty ji nezmění a Read-only SD se na ni nevztahuje.
Platí to i tehdy, když vložíte tentýž soubor, který tam vložila karta.
Kartě ji vrátí až další MOUNT nebo nové připojení karty. Když MOUNT
skončí chybou (soubor na kartě chybí) nebo obraz karty nejde otevřít
(soubor není platná disketa), dostanete mechaniku zpět i se svým obrazem.
Když váš obraz při vrácení chybí nebo nejde otevřít, mechanika zůstane
prázdná a nastavení v INI se nezmění. Po konci přehrání záznamu vstupů se
do mechaniky vrátí obraz, který v ní byl předtím, i s tím, komu patří.

Quick Disk, který karta převzala, můžete také přepnout v menu Quick Disku
(například na MZ-1F11 s vlastním obrazem). Vaše volba pak platí do
příštího zapnutí nebo vypnutí karty: reset MZ, výměna strany ani MOUNT 5
mechaniku zpět nevezmou (MOUNT 5 zapíše `qd.cfg` a ohlásí chybu; nový
obraz karta vloží až při příštím zapnutí).
Odpojení karty vrátí Quick Disku stav z doby před připojením karty:
odpojený zůstane odpojený, virtuální virtuální, jinak MZ-1F11 s obrazem
z nastavení. V INI zůstává vždy vaše volba Quick Disku. Totéž platí, když
mechaniku dá kartě načtený snapshot, i kartě, která už připojená byla, ale
Quick Disk nedržela: odpojení karty vrátí mechanice stav z doby před
načtením.

Karta nezavře obraz s neuloženými změnami, které nejde uložit (soubor jen
pro čtení, plný disk; viz README.md, oddíl Neuložitelné změny). Připojení
karty, která převezme Quick Disk, nejdřív uloží změny vašeho obrazu Quick
Disku; odpojení karty, změna jejího firmwaru a SD root nejdřív uloží změny
obrazů disket, které karta drží. Když to nejde, zásah se odmítne, karta
zůstane, jak byla, a okno Unsaved changes nabídne **Change without saving**
(u odpojení **Disconnect without saving**); MCP `emu_periph_attach`
a `emu_periph_detach` s `kind: "unicard"` vrátí chybu `Unsaved changes: ...`
a s `discard_unsaved: true` změny zahodí. Zahodí se jen změny média, které
zásah opravdu zavře: když se karta po změně firmwaru nebo SD root znovu
nepřipojí (kontrola běhových souborů), Quick Disk, který zůstal
v mechanice, si změny ponechá. Obraz Quick Disku karty (`qd.cfg`)
mechaniku s takovými změnami nepřevezme (zůstane vaše, konzole má o tom
řádek). Platí to i pro připojení karty, která zavádí manažer z ROM Disku
a obraz `qd.cfg` vkládá až po zapnutí: karta se připojí (zásah je
provedený, okno Unsaved changes se neukáže), emulátor to ohlásí zprávou
a obraz karty vloží až reset MZ, když změny vaší diskety půjde uložit
(nebo ji vysunete). Příkaz MOUNT do mechaniky karty, jejíž obraz takové změny má,
skončí chybou.

Když za RAM disku karty změníte MZ-1R18 v menu **Memory Disk** (velikost,
typ, odpojení), emulátor RAM disk karty nejdřív zapíše na kartu SD a pak
použije vaše nastavení s vaším záložním souborem; data karty se do něj
nedostanou. Když RAM disk karty zapsat nejde, nezmění se nic.

Když obraz RAM disku karty je tentýž soubor jako záloha MZ-1R18 nebo Peziku,
obraz Quick Disku nebo diskety (i přes jinou cestu nebo pevný odkaz), zapisuje
do něj jen jedno médium (oddíl Jeden soubor, jeden zapisovatel v README.md).
Příkaz MOUNT 4 obrazu, do kterého už zapisuje jiné médium, skončí chybou
(stejně jako obraz, který nejde otevřít) a dosavadní RAM disk zůstane;
s Read-only SD karta obraz připojí, protože do něj nezapisuje. Při startu
emulátoru a při načtení snapshotu karta obraz připojí a MZ-1R18 nebo Pezik
ustoupí (záložní soubor se nezapisuje); vůči Quick Disku a disketě ustoupí
karta (změny RAM disku karty zůstanou v paměti, dokud karta obraz znovu
nepřipojí). Změnu zálohy MZ-1R18 na obraz připojený kartou emulátor odmítne
se zprávou. Odmítnutý obraz i RAM disk karty, který ustoupil, ukazuje menu
HW & Devices > Unicard pod položkou připojení (s cestou obrazu v bublině).

Strany obrazu Quick Disku mění karta sama (0.37 i 0.26): po vypnutí motoru
Quick Disku karty a uplynutí `QD_CHANGE` sekund otevře další stranu obrazu.
V cestě obrazu z `qd.cfg` (nebo z příkazu MOUNT 5) najde první tečku (i když
je v adresáři); je-li dva znaky před ní `_` nebo `-`, zvýší znak těsně před
tečkou o jedna (`HRA_A.MZQ` -> `HRA_B.MZQ`, `HRA-1.MZQ` -> `HRA-2.MZQ`).
Když další soubor na kartě SD není, otevře znovu tentýž; zpět na první stranu
se nevrací. Zapnutí motoru před uplynutím času výměnu zruší, reset MZ vloží
zase obraz podle `qd.cfg`. `QD_CHANGE` se čte z `unicard/unicard.cfg`
(sekce `[MZ]` nebo řádky před první sekcí, např. `QD_CHANGE = 5`) při
připojení karty; výchozí a při hodnotě 0 nebo záporné 3. Firmware 0.26 nečte
poslední řádek souboru, který nekončí koncem řádku. Čas běží podle emulace
(snímky MZ), takže záznam a přehrání vstupů i snapshot uprostřed čekání se
chovají stejně. Týká se jen obrazu karty, ne zavaděče Unicard ani obrazu
uživatele. **Auto-change Quick Disk side** (INI `qd_auto_change`, výchozí
zapnuto) výměnu vypne: obraz pak zůstává, i když by ho karta vyměnila.
Volba je ve snapshotu; při záznamu a přehrávání vstupů ji nejde změnit.

Když karta při výměně neotevře ani další, ani dosavadní soubor (smazaný,
s atributem jen pro čtení), zůstane jako skutečná karta bez souboru: mechanika
patří dál kartě, ale čtení vrací stále tutéž stránku 512 B starého obrazu
(tu, ve které program četl naposledy) a zápisy se nikam neuloží. Na MZ-800
a MZ-700 se v okně Quick Disku ukáže jméno `[unicard:no-medium]`. Další
vypnutí motoru zkusí výměnu znovu; obraz podle `qd.cfg` vloží znovu i reset
MZ nebo MOUNT 5.

Změny v RAM disku se na kartu SD zapisují jako na skutečné kartě:

- **0.37:** změněné bloky 512 B po 1 s bez zápisu, při resetu MZ všechny hned.
- **0.26:** změněná stránka 512 B při přechodu na jinou stránku a po 1 s bez
  zápisu; reset ji nezapisuje.

Příkaz karty MOUNT 4 nejdřív zapíše změny dosavadního obrazu, takže nové
připojení téhož obrazu nic neztratí. U 0.26 se tím emulátor liší od firmwaru
karty, který změněnou stránku při MOUNT 4 nezapíše.

Když se zápis na kartu SD nepovede (například soubor obrazu je dočasně
nedostupný), změny zůstanou v paměti a emulátor to zkusí znovu po další
sekundě. Obraz, který nejde uložit, se nevymění (MOUNT 4 skončí bez nového
obrazu, dosavadní zůstane se změnami) a při odpojení karty se odpojí až po
úspěšném zápisu, aby změny nezmizely.

## Síť (0.37 a 0.26)

Firmware 0.37 a 0.26 mají síťový port a emulátor ho připojuje k síti
počítače: spojení TCP, která program na MZ otevře, otevírá emulátor jako
běžná spojení počítače a jména překládá stejně jako ostatní programy
počítače. Servery tedy vidí adresu počítače. Firmware uc1 síť nemá.

**Síťový kabel** je ve výchozím stavu zapojený. Vytáhnout ho jde v menu
**HW & Devices > Unicard > Network > Network cable connected** (u uc1 je
podmenu zašedlé), v INI (`[UNICARD] net_cable = 0`) nebo přes MCP
(`emu_settings_set` s klíčem `UNICARD/net_cable` a hodnotou `false`).
Karta změnu pozná při nejbližší kontrole linky (nejvýš do 1 s). Bez kabelu
karta nic neposílá a nic nepřijímá. Spojení otevřená před vytažením zůstanou
jako na skutečné kartě: data, která program mezitím pošle, karta opakuje a po
zapojení odejdou; když se je nepodaří doručit ani po dvanáctém opakování,
karta spojení zruší. Nečinné spojení zůstane.

**Časové meze karty běží v čase emulace.** Karta 0.37 čeká na data ze
serveru cloudu nejdéle 10 s a na odpověď relay nejdéle 15 s; obojí se
počítá v čase emulovaného počítače, ne podle hodin vašeho počítače. Při
rychlosti emulace nad 100 % má proto skutečný server na odpověď úměrně
méně času: v režimu MAX SPEED může z 10 s zbýt jen zlomek sekundy a
požadavek pak skončí chybou, i když je síť v pořádku. Programy, které
pracují se sítí, pouštějte v běžné rychlosti.

Co karta pošle do sítě sama a co na pokyn programu:

| Firmware | Kdy | Co |
|----------|-----|----|
| 0.37 | 2 s po připojení k síti, pak každých 60 s | kontrola cloudu: přeloží jméno `CLOUDHOST` (výchozí `api.mzpico.com`) a pošle požadavek HTTP `GET /list?path=/` na port 80; výsledek je položka `CLOUD` v přehledu stavu karty (GETCONFIG STATUS) |
| 0.37 | jen s `TIMEZONE` v `unicard/network.cfg`, od připojení k síti, dokud hodiny nenastaví | přeloží jméno `NTP_SERVER` (výchozí `pool.ntp.org`); dotaz na server času emulátor neposílá (viz [rozdíly](#rozdíly-proti-skutečné-kartě)) |
| 0.37 | jen když program použije příkazy NET | spojení s relay (`NETRELAY`, výchozí `api.mzpico.com:80`, nebo `NETRELAYADDR`) |
| 0.37, 0.26 | jen když program použije TCP, DNS nebo svazek `cloud:` (0.37) | spojení a dotazy, které program chce |

Firmware 0.26 sám do sítě nic neposílá. Server DHCP (0.37 s `DHCP=1`
v `unicard/network.cfg`) nahrazuje virtuální server emulátoru, do sítě
nic nejde. Nastavení sítě ze souboru `unicard/network.cfg` (u 0.26 i ze
sekce `[NETWORK]` v `unicard/unicard.cfg`) čte karta při zapnutí, i bez
kabelu; u 0.26 tak TCPSTATUS hned po zapnutí ukazuje `TCPADDR`
a `TCPPORT`.

### Kam se karta smí spojit

Co program na MZ smí, určuje uživatel v menu **HW & Devices > Unicard >
Network** (u uc1 je podmenu zašedlé), v INI nebo přes MCP. Program na MZ
pravidla měnit nemůže. Výchozí nastavení pouští jen webové servery na
internetu.

**Profil** (`[UNICARD] net_profile`):

| Profil | Menu | Povolené cíle bez vlastních pravidel |
|--------|------|---------------------------------------|
| `internet` (výchozí) | Internet (web ports) | veřejné adresy internetu, porty TCP 80 a 443 |
| `internet_lan` | Internet and local network | navíc soukromé sítě 10.0.0.0/8, 172.16.0.0/12 a 192.168.0.0/16, porty 80 a 443 |
| `custom` | Custom rules only | jen cíle z `net_allow` |
| `loopback` | This computer only | jen 127.0.0.0/8 (servery na tomto počítači), všechny porty; jména se nepřekládají |
| `all` | Everything | všechny adresy a porty kromě pevných zákazů a `net_deny` |
| `off` | Off | žádné spojení ani překlad jména; co firmware vidí na síťovém portu, dál určuje kabel |

"Veřejná adresa" je adresa mimo všechny rozsahy v tabulce níže. Firmware 0.37
se v profilu `internet` dostane ke cloudu MZPico (port 80) i k relay
s výchozím `NETRELAY`.

**Vlastní pravidla** (`net_allow`, `net_deny`; v menu **Advanced rules...**):
položky oddělené čárkou ve tvaru `cíl:port`. Cíl je adresa IPv4, síť
s prefixem (`192.168.1.0/24`, prefix 0 až 32, bity za prefixem nulové) nebo
`public` (veřejné adresy jako u profilu `internet`). Port je číslo 1 až
65535, rozsah (`6500-6510`) nebo `*`. Jména DNS v pravidlech být nesmí.
Příklad: `net_allow = 192.168.1.50:6502, public:23`. `net_allow` povoluje
cíle navíc k profilu, `net_deny` zakazuje a má přednost před vším povoleným.
Seznam má nejvýš 64 položek.

Neplatné pravidlo v INI při startu síť vypne (jako profil `off`); emulátor
ohlásí klíč a položku v konzoli a v menu **Network** červeně. Neplatnou
hodnotu z dialogu nebo z MCP emulátor odmítne celou a platí dál předchozí
pravidla; dialog nepustí OK, dokud pravidla nejsou platná.

**Pořadí:** kabel vytažený nebo profil `off` = zákaz; režim offline (viz
níže) pustí jen 127.0.0.0/8; pak pevné zákazy, `net_deny`, `net_allow`
a nakonec profil. Pevné zákazy žádné pravidlo ani profil `all` neotevře:

| Cíl | Proč | Zdroj |
|-----|------|-------|
| 0.0.0.0/8 | "this network", ne cíl | RFC 791 |
| 224.0.0.0/4 | multicast | RFC 1112 |
| 240.0.0.0/4 včetně 255.255.255.255 | rezervované, všesměrové vysílání | RFC 1112 kap. 4, RFC 919 |
| 192.0.2.0/24, 198.51.100.0/24, 203.0.113.0/24 | dokumentační sítě | RFC 5737 |
| 169.254.169.254, 169.254.170.2 | služby metadat cloudu (AWS EC2, AWS ECS) | [AWS IMDS](https://docs.aws.amazon.com/AWSEC2/latest/UserGuide/instancedata-data-retrieval.html), [AWS ECS](https://docs.aws.amazon.com/sdkref/latest/guide/feature-container-credentials.html) |
| 100.100.100.200 | služba metadat Alibaba Cloud | [Alibaba Cloud](https://www.alibabacloud.com/help/en/ecs/user-guide/view-instance-metadata/) |
| 168.63.129.16 | služby platformy Azure | [Azure](https://learn.microsoft.com/en-us/azure/virtual-network/what-is-ip-address-168-63-129-16) |
| port 0, port serveru MCP emulátoru | na každé adrese | - |

Rozsahy, které otevře jen pravidlo `net_allow` nebo profil `all` (profil
`loopback` otevře 127.0.0.0/8, `internet_lan` soukromé sítě):

| Rozsah | Co to je | Zdroj |
|--------|----------|-------|
| 127.0.0.0/8 | tento počítač | RFC 1122 |
| 10.0.0.0/8, 172.16.0.0/12, 192.168.0.0/16 | soukromé sítě | RFC 1918 |
| 100.64.0.0/10 | sdílený adresní prostor poskytovatelů | RFC 6598 |
| 169.254.0.0/16 | adresy linky | RFC 3927 |
| 198.18.0.0/15 | měření výkonu sítí | RFC 2544 |

Rozsahy podle registru IANA
[IPv4 Special-Purpose Address Registry](https://www.iana.org/assignments/iana-ipv4-special-registry/iana-ipv4-special-registry.xhtml)
a [IPv4 Multicast Address Space Registry](https://www.iana.org/assignments/multicast-addresses/multicast-addresses.xhtml).

Omezení: emulátor nezjišťuje adresy vlastních síťových rozhraní počítače.
Profil `internet` proto pustí spojení na veřejnou adresu tohoto počítače
(port 80 nebo 443) a `internet_lan` na jeho adresu v místní síti; zakázat
je jde pravidlem `net_deny`.

**Jména:** úspěšný překlad jména spojení nepovoluje, adresa z něj projde
stejnou kontrolou. Systémový překlad jmen se používá jen v profilech
`internet`, `internet_lan`, `custom` a `all`; v profilech `internet`
a `internet_lan` emulátor nepřekládá jména bez tečky ani jména v `.local`
(karta dostane "jméno nenalezeno").

**Limity** pro celý běh emulátoru (zvolené hodnoty): nová spojení TCP
nejvýš 60 za minutu se špičkou 8, systémové překlady jmen nejvýš 30 za
minutu se špičkou 4; počítají se i neúspěšné pokusy, reset MZ ani snapshot
je neobnoví.

**Co vidí program a uživatel:** zakázané spojení skončí, jako by server
neodpověděl (karta nechá navazování vypršet), zakázaný překlad jako
neúspěšný dotaz DNS. Emulátor zákaz ohlásí v konzoli (první pokus o každý
cíl, při změně pravidel a na konci souhrn opakování) a v menu **Network**
ukáže poslední zakázaný cíl s důvodem a počtem zákazů od spuštění. Změna
pravidel platí hned: otevřená spojení, která pravidla už nepouštějí, skončí
bez odeslání čekajících dat (pro program jako výpadek serveru) a čekající
překlady jmen selžou.

Volby v INI, sekce `[UNICARD]`:

| Klíč | Výchozí | Význam |
|------|---------|--------|
| `net_cable` | 1 | síťový kabel zapojený |
| `net_profile` | `internet` | profil (viz výše) |
| `net_allow` | prázdný | povolené cíle navíc k profilu |
| `net_deny` | prázdný | zakázané cíle, mají přednost |
| `net_allow_loopback` | 0 | jen pro starší INI: 1 se při startu převede na `127.0.0.0/8:*` na konci `net_allow` a klíč se vynuluje (uloží se s INI) |
| `net_dhcp_ip` | 192.168.1.100 | adresa, kterou virtuální server DHCP přidělí kartě 0.37; 0.0.0.0 = v síti není server DHCP (karta po pěti pokusech použije statickou adresu z `network.cfg`) |
| `net_dhcp_netmask` | 255.255.255.0 | maska z DHCP |
| `net_dhcp_gateway` | 192.168.1.1 | brána z DHCP |
| `net_dhcp_dns` | 192.168.1.1 | první server DNS z DHCP |
| `net_dhcp_dns2` | 0.0.0.0 | druhý server DNS z DHCP (0.0.0.0 = žádný) |

Adresy z DHCP vidí jen program na MZ; spojení jdou vždy přes síť počítače.
Neplatná adresa v INI se při startu nahradí výchozí (s varováním).

**Režim offline** pro skripty a testy: s proměnnou prostředí
`MZ800EMU_UNICARD_NET=offline` emulátor nepoužije síť ani překlad jmen
počítače. Jména zná jen z proměnné `MZ800EMU_UNICARD_NET_HOSTS` ve tvaru
`jméno=a.b.c.d[,jméno=a.b.c.d...]` (ostatní jména karta nenajde) a spojí se
jen s tímto počítačem (127.0.0.0/8), a to jen když ho pravidla pustí
(`net_allow = 127.0.0.0/8:*` nebo profil `loopback`). Kontrola cloudu 0.37
pak skončí stavem `FAIL`. Testy emulátoru běží v režimu offline všechny
a s vypnutými limity četnosti (`MZ800EMU_UNICARD_NET_RATE=off`). Jména z `MZ800EMU_UNICARD_NET_HOSTS` platí i bez režimu offline
(přeloží se bez dotazu do sítě).

## Snapshot, krok zpět a záznam vstupů

Snapshot a krok zpět ukládají stav karty (rozpracovaný příkaz, otevřený
soubor a pozice v něm, výpis adresáře, pracovní adresář, u uc3 i jednotky
karty, u 0.37 i stav zavaděče). Obsah karty SD součástí snapshotu není; zápis
na kartu SD ukončí historii kroku zpět. Otisk stroje (`emu_machine_hash`)
má pro kartu vlastní část `unicard`.

Soubor, adresář nebo obraz Quick Disku ze snapshotu se otevře jen tehdy,
když skutečně leží v kořeni karty SD: emulátor po rozvinutí všech odkazů
ověří, že kořen karty SD je jeho nadřazeným adresářem (podle identity
adresářů v souborovém systému, ne podle textu cesty). Symbolický odkaz nebo
adresářové propojení (junction) uvnitř karty SD, které vede mimo ni,
snapshot neotevře; odkaz s cílem uvnitř karty SD funguje. Když to emulátor
ověřit nemůže, soubor neotevře. Nehlídá změnu adresářů na disku počítače,
kterou jiný program udělá přesně mezi ověřením a otevřením.

Neuložené změny RAM disku karty nese snapshot (s volbou **Include RAM disk content**)
jen pro stejný obraz. Když je při načtení připojený jiný obraz (jiná karta
SD nebo jiný soubor), zůstane beze změny i s délkou souboru.

Snapshot, který kartu připojí (karta před načtením připojená nebyla), převezme
Quick Disk stejně jako připojení z menu: odpojení karty pak vrátí Quick Disku
stav z doby před načtením (odpojený, virtuální, MZ-1F11) a v INI zůstane vaše
volba. Snapshot s Pezikem 0E8h nad RAM diskem karty: RAM disk karty se zapíše
na kartu SD a uvolní porty; když ho zapsat nejde, zůstane a Pezik 0E8h se
nepřipojí (README.md, oddíl Memory Disk MZ-1R18 a snapshoty).

Síť: snapshot a krok zpět nesou stav sítě karty, ne spojení počítače. Po
načtení snapshotu spojení padají, jako by server spadl. Záznam vstupů
ukládá všechno, co síť kartě doručila (i vytažení a zapojení kabelu za
záznamu), a přehrání síť nepoužívá: server nic nedostane a kabel během
přehrávání změnit nejde. Čas, který karta 0.37 dostane přes NTP, je při
záznamu i přehrání čas záznamu. Síť ani kabel historii kroku zpět
nepřeruší: v minulosti karta dostává data z historie a spojení počítače
čekají; když emulace dojede do bodu, odkud krok zpět začal, spojení
pokračují. Pokračování z dřívějšího bodu (zásah v minulosti, i vytažení
nebo zapojení kabelu) historii za tímto bodem zahodí a pro kartu je to
výpadek sítě.

Reset, který vyvolá karta (příkaz BOOT, GDGSYNC), se do záznamu vstupů
nezapisuje: při přehrání ho vyvolá tatáž instrukce programu. Kódy vložené
do fronty kláves RKEY nástrojem `emu_unicard_rkey` jsou vstup: záznam je
uloží a přehrání je vloží ve stejném snímku. Fronta je součástí snapshotu.

## MCP

`emu_periph_attach(kind="unicard")` a `emu_periph_detach(kind="unicard")`
kartu připojí a odpojí stejně jako položka **Unicard Connected** v menu;
odpověď nese v `type` identifikátor firmwaru. Firmware se přes MCP nevolí.

`emu_unicard_rkey(codes=[...], clear=false)` plní frontu vzdálených kláves
firmwaru 0.37 (příkaz RKEY 9Ch): program na MZ, který se karty na klávesy
ptá, čte jeden kód na příkaz RKEY (zápis 9Ch na port 50h, čtení portu 51h,
prázdná fronta = 00h). Na skutečné kartě frontu plní příkaz `KEY` shellu
karty (sériová linka, telnet); nástroj dělá totéž: fronta má 64 kódů, kódy,
které se nevejdou, karta nepřijme (`added` je menší než `requested`),
`clear` frontu nejdřív vyprázdní (`KEY CLR`), bez kódů a bez `clear`
nástroj jen vrátí stav fronty (`queued`); takové volání je čtení, záznam
vstupů ho neukládá a stav stroje nemění. Reset MZ frontu vyprázdní. Klávesnici MZ fronta
neovlivní, programy, které čtou jen klávesnici (hry), kódy nevidí. Kódy si
určuje program, karta je předává beze změny. Firmware uc1 a 0.26 frontu
nemají a nástroj skončí chybou, stejně jako bez připojené karty.

Síťový kabel karty se přes MCP zapojuje a vytahuje nástrojem
`emu_settings_set` s klíčem `UNICARD/net_cable` (`true` nebo `false`).
Stejně se mění pravidla sítě (`UNICARD/net_profile`, `UNICARD/net_allow`,
`UNICARD/net_deny`; i během záznamu vstupů, ne při přehrávání) a rezerva
místa na kartě SD (`UNICARD/sd_min_free_mb`). Neplatnou hodnotu nástroj
odmítne a nic nezmění. Zakázaná spojení a překlady hlásí událost
`unicard.network_blocked` (přihlášení `emu_event_subscribe`).

Viz [mcp-server/tools-overview.md](../mcp-server/tools-overview.md).

## Čekací stavy karty

Karta podrží procesor signálem /WAIT, dokud přístup neobslouží. Emulátor to
modeluje u firmwarů uc3 podle měření vývojáře firmwaru na kartě v MZ-800 PAL
(průměr přes 65 536 přístupů, takty T navíc proti portu bez zařízení):

| Firmware | IN 50h (stav) | IN 51h (data) | OUT 50h (příkaz) | OUT 51h (data) |
|----------|---------------|---------------|------------------|----------------|
| 0.37 | 29,5 | 33,6 | 3,0 | 23,6 |
| 0.26 | 20,1 | 22,0 | 2,1 | 18,5 |

- Zrcadla 52h a 53h čekají jako 50h a 51h (měřené byly jen 50h a 51h).
- Skutečná karta odpovídá podle toho, kde právě je ve své hlavní smyčce,
  takže délka jednotlivých přístupů kolísá. Emulátor dává celé takty a zlomek
  si sčítá zvlášť pro každý z těchto čtyř druhů přístupu; průměr přes mnoho
  přístupů tak sedí s tabulkou a přehrání záznamu vstupů i načtení snapshotu
  dávají stejné délky (součet zlomků je součástí stavu karty).
- 0.26 je v emulátoru pro MZ-700 a MZ-1500; tam se neměřilo, platí čísla
  z MZ-800 (hlavní smyčka firmwaru je podle vývojáře stejná).
- Firmware uc1 přístupy neprodlužuje (neměřeno).
- Přístup z debuggeru (MCP `emu_io_read` a `emu_io_write`, `port[N]!`
  v podmínce breakpointu) se neprodlužuje.

Firmware 0.26 na MZ-700 a MZ-1500 navíc prodlouží zápis na porty, které
odposlouchává (bez karty, s jiným firmwarem a na ostatních portech beze
změny):

| Stroj | Porty |
|-------|-------|
| MZ-700 | CEh, CFh, E0h až E6h, F0h |
| MZ-1500 | CCh, CEh, CFh, E1h, E3h až E6h, F0h, F1h |
| oba, když karta při zapnutí přečetla kořen SD | D2h, D3h, D4h, D7h |

- CCh až CFh, E0h až E3h a D2h, D3h, D4h, D7h: +1 T (karta je pouští hned;
  vývojář firmwaru to změřil s verzí 0.36 na MZ-800).
- E4h až E6h: +2 T (karta je pouští až po přečtení dat ze sběrnice).
- F0h až F3h (paleta, na MZ-1500 i PCG): karta je pouští až po přepočtu
  palety, ještě později; neměřeno, emulátor je neprodlužuje.
- S firmwarem 0.26 se tyto délky neměřily. +2 T je z měření na MZ-700 PAL
  s kartou (`OUT (0E4h)` +2 T), které proběhlo s mnohem starším firmwarem
  karty (verze neznámá); na MZ-1500, také se starším firmwarem, vyšlo
  `OUT (0E4h)` +1 T.
- Firmware 0.37 na MZ-800 tyto zápisy neprodlužuje (podle vývojáře od 0.37).

## Rozdíly proti skutečné kartě

Všechny firmwary:

- Pořadí výpisu adresáře je dané emulátorem, ne pořadím položek na FAT: podle
  jména bez ohledu na velikost písmen, u uc3 navíc adresáře první. Aliasy
  `~1` se přidělují v tomto pořadí.
- Příkazy karty (OPEN, CLOSE, SEEK, zápis bajtu, který zaplní stránku na SD,
  MOUNT, UNLINK, ...) jsou hotové hned; čekací stavy se modelují jen
  u jednoho přístupu na port (viz Čekací stavy karty). Skutečná karta drží
  /WAIT u delších příkazů po dobu práce se SD, což závisí na konkrétní kartě
  SD a stavu souborového systému. Pro představu z měření vývojáře firmwaru:
  0.37 OPEN 2,6 až 4,9 ms, CLOSE po zápisu 7 až 48 ms, SEEK daleko ve 100 MB
  souboru 15 ms, SETCONFIG 24 ms, UNLINK 6,8 ms; 0.26 OPEN 2,6 až 3,7 ms,
  nejdelší bajt při zápisu 11,7 ms, SEEK daleko 16,7 ms. Uc1 bez měření.
- Časy, atributy a volné místo jsou z disku počítače; volné místo je
  zmenšené o rezervu `sd_min_free_mb`.
- Při odpojení karty a ukončení emulátoru se rozpracovaný zápis do souboru
  dokončí (skutečná karta ho při vypnutí ztratí).

Firmware uc3 (0.37 a 0.26):

- Jména, která na FAT být nemohou (neplatné znaky, dvě jména lišící se jen
  velikostí písmen, jméno končící tečkou nebo mezerou), ve výpisu chybí.
  Soubor se jménem dlouhým přesně 32 znaků jde najít jen přes alias 8.3.
- Smazání nebo přejmenování otevřeného souboru a přesun adresáře do
  vlastního podadresáře skončí chybou přístupu (karta je provede).
- Prodloužení souboru posunem za jeho konec doplní nuly (na kartě zůstane
  obsah starých clusterů).
- INTCALLER vrací vždy 00h (karta v něm hlásí přerušení svého řadiče disket
  a sériové linky; mechaniky karty obsluhuje řadič FDC emulátoru a sériovou
  linku karty emulátor nemá).
- Hodiny karty: platné datum a čas z RTCSETD a RTCSETT mění jen posun proti
  hodinám počítače, který platí do ukončení emulátoru (karta má hodiny
  zálohované baterií).
- Síť: spojení a překlad jmen dělá počítač (karta nemá v síti vlastní
  adresu). Data ze sítě karta dostává na konci snímku emulace, nejvýš
  o 20 ms později než na kartě.
- Síť: příchozí spojení karta nepřijímá, server FTP a shell přes telnet
  karty emulátor nemá.
- Reset MZ příkazem BOOT proběhne hned před další instrukcí (karta nechá
  procesor asi 250 ms čekat a pak ho resetuje).
- Kde firmware nechává hodnotu nedefinovanou nebo přetéká jeho buffer
  (parametry po neznámém příkazu, příliš dlouhé jméno, u 0.26 i čtení
  výstupu po neznámém příkazu), vrací emulátor 00h a jméno ořízne nebo
  zpracuje celé.
- Bez souboru `fdN.cfg` zůstane v mechanice obraz uživatele (na kartě je
  mechanika prázdná).
- Quick Disk karty: obraz kratší než 61455 bajtů karta při vložení
  prodlouží, emulátor ho nemění.
- Quick Disk karty bez souboru (po neúspěšné výměně strany) čte stále jen
  stránku posledního přístupu; karta navíc jednou přepne na předčtenou
  stránku za ní.
- EMM a SASI karty emulátor nemá.

Firmware 0.37:

- Zavaděč karty po resetu (RAM disk se zavaděčem na portech F8h a F9h)
  karta ve výchozím nastavení nepodává a manažer se zavádí z Quick Disku
  (viz Zavedení manažeru, ROM Disk ve stavu Unicard). Bez tohoto stavu karta
  na porty 0A8h, 0A9h ani 0F8h až 0FAh nesahá. RAM disk karty podle
  `ramdisc.cfg` obsluhuje i bez něj.
- Prázdnou mechaniku A řadiče FDC karta před IPL skrývá jen s volbou
  **Hide empty floppy drive A from IPL** (výchozí vypnuto).
- Čtení výstupu po neznámém příkazu vrátí poslední bajt, který karta vrátila
  při čtení stavu nebo dat (jako vydaný program karty; na kartě neměřeno).
  Čtení RAM disku, Quick Disku a mechanik karty, která na kartě mění tutéž
  hodnotu, se do ní v emulátoru nepromítnou.
- OpenCPU: 64 KB paměti, program pro procesor karty se nespustí (příkaz je
  hned hotový); po zapnutí je paměť nulová.
- Síť: MAC adresa je pevná 00:1C:EE:00:00:00 (karta ji odvozuje z čísla
  svého procesoru); `HWADDR` v `network.cfg` ji přepíše.
- Síť: DHCP obsluhuje virtuální server emulátoru (volby `net_dhcp_*`),
  adresu přidělí 1 s poté, co karta zjistí kabel; obnova pronájmu se
  nemodeluje.
- Síť: jméno přeloží počítač při každém dotazu znovu (karta si přeložená
  jména na dobu jejich platnosti pamatuje).
- NTP: karta nepošle dotaz na server času. Za 50 ms po přeložení jména
  `NTP_SERVER` dostane čas počítače v UTC (doba zvolená, na kartě neměřená)
  a podle `TIMEZONE` z něj spočítá místní čas jako skutečná karta. Server
  tedy NTP umět nemusí; jméno, které se nepřeloží (i v režimu offline),
  vede k opakovaným pokusům a stavu `FAIL` jako na kartě.
- Cloud a NET: hlavička `User-Agent` je `Unicard (mz800emu)` místo
  `Unicard`.
- Řadič disket karty: mechaniky karty obsluhuje řadič FDC emulátoru.
- RAM disk karty je RAM disk MZ-1R18 emulátoru: karta má obraz, jen když
  je MZ-1R18 připojený.
- Připojení karty za běhu MZ neresetuje (skutečná karta se zapíná s počítačem
  a po startu ho resetuje).
- COPY kopíruje po krocích 4 ms emulovaného času; na kartě závisí rychlost
  na kartě SD.
- Shell karty (sériová linka, telnet) emulátor nemá; frontu kláves RKEY
  plní nástroj MCP `emu_unicard_rkey` (viz MCP): za běhu na hranici snímku
  emulace, v pauze tam, kde emulace stojí (skutečná karta kódy přijme
  kdykoli).

Firmware 0.26:

- Quick Disk karty na MZ-1500 (porty 74h až 77h) používá stejný model
  Quick Disku jako vestavěná mechanika.
- Síť: jména překládá počítač; karta posílá dotazy DNS vždy na server
  OpenDNS 208.67.222.222 (`DNSADDR` v `network.cfg` na to vliv nemá).
- TCPSEND s délkou nad 253 bajtů: karta 0.26 délku nekontroluje a pošle
  i obsah své paměti za bufferem parametrů; emulátor pošle stejný počet
  bajtů, ale místo paměti za bufferem 00h (co karta za bufferem má,
  neznáme).
- RTCSETD a RTCSETT hodnoty nekontrolují (kontrola s chybou 2 je od 0.27)
  a hodiny karty je přijmou jako karta: rok se uloží jako `rok - 20`
  v jednom bajtu (1980 až 1999 přeteče, RTCGETD pak vrátí 2076 až 2095),
  den, měsíc a čas jako BCD oříznuté na šířku polí hodin (den 45 -> 05,
  minuta 99 -> 19); RTCSETD vynuluje den v týdnu. S neplatnou hodnotou
  (31.02., 32.01., 24:59:58, 23:59:60, ...) hodiny počítají dál jako na kartě
  (31.02. -> 01.03., 32.01. -> 33.01., 31.13. -> 01.14., 24:59:59 -> 25:00:00,
  23:59:60 -> 23:59:61): pole přeteče jen ze své poslední platné hodnoty,
  jinak se zvýší o 1. Změřeno deset takových přechodů; co měřením pokryté
  není (např. 30.02., desítky větší než šířka pole), je model emulátoru.
  Neplatný čas se počítá od nastavení podle času počítače (se záznamem vstupů
  podle emulovaného času) a drží se ve stavu karty (snapshot); den v týdnu
  žádný příkaz 0.26 nevrací.
- Výměna strany Quick Disku s cestou obrazu delší než 31 znaků: 0.26 si
  přepíše paměť (chyba opravená ve 0.37), emulátor se chová jako 0.37.
- RAM disk karty obsluhuje RAM disk MZ-1R18 emulátoru: zápis adresy na
  porty F8h a F9h a zavádění z RAM disku karty nejsou.
- Na MZ-700 se emuluje stejný zdrojový kód 0.26 jako pro MZ-1500 (text
  verze `MZ700 v0.26`); vydaná 0.26 pro MZ-700 není.
