/**
 * @file   io_window_logic.h
 * @brief  Logika okna I/O Ports bez ImGui: obraz ringu historie I/O a stálá identita jeho událostí.
 *
 * Ring historie (emulator/debugger/io_history.h) se čte logickým indexem
 * (0 = nejstarší). Po zaplnění ringu se s každou novou událostí indexy
 * posunou, takže index není identita události. Okno proto drží výběr,
 * kontextovou nabídku i seznam viditelných řádků v pořadových číslech
 * (dále "seq", stejně jako okno Events, viz event_viewer_logic.h): událost
 * má po celou dobu života v ringu stejné seq, novější událost má vyšší.
 *
 * Ring historie na rozdíl od ringu událostí nemá čítač zapsaných událostí
 * ani číslo segmentu. Pořadová čísla proto počítá okno samo z posunu
 * zapisovací pozice mezi dvěma snímky (st_IOW_RING_POS). Posun je znám jen
 * modulo kapacita; že ring mezi snímky nepřetekl celý, se ověřuje
 * porovnáním nejnovější události minulého snímku s událostí, která má
 * v ringu ležet na jejím místě. Když nesouhlasí (nebo se ring vyprázdnil či
 * změnil kapacitu), pořadová čísla začínají znovu.
 *
 * Ring zapisuje emu vlákno bez zámku. Okno si proto stav ringu přečte
 * jednou za snímek do obrazu (st_IOW_RING_SNAP) a události čte přes něj:
 * převod indexu na místo v poli se tak během snímku nemění, i když emu
 * vlákno mezitím zapisuje (nejstarší události obrazu pak mohou nést už
 * novější obsah; proto výběr drží i kopii události a porovnává ji).
 *
 * Funkce tohoto modulu nevolají ImGui a nečtou globální stav kromě toho,
 * který dostanou parametrem; dají se zkoušet samostatně
 * (tests/ui/test_d9c_ioports.cpp).
 *
 * @par Vlákna
 * Jen vlákno, které struktury vlastní (UI vlákno).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef IO_WINDOW_LOGIC_H
#define IO_WINDOW_LOGIC_H

#include <cstddef>
#include <cstdint>

extern "C" {
#include "emulator/debugger/io_history.h"
}

/**
 * @brief Obraz stavu ringu historie I/O přečtený jednou za snímek.
 *
 * Invarianty (po iow_ring_snap_read()): `count <= capacity`; při
 * `capacity > 0` je `head < capacity`; `events == NULL` jen s `count == 0`.
 * Ukazatel `events` patří ringu; platí, dokud emu vlákno ring nerealokuje
 * (změna kapacity jde přes synchronní příkaz z UI vlákna, během snímku se
 * tedy nestane).
 */
struct st_IOW_RING_SNAP {
    const st_IO_HISTORY_EVENT *events; /**< pole událostí ringu */
    size_t capacity;                   /**< kapacita ringu */
    size_t head;                       /**< místo příštího zápisu */
    size_t count;                      /**< počet platných událostí */
    bool overflow;                     /**< ring už přepisuje nejstarší události */
};

/**
 * @brief Přečte stav ringu do obrazu.
 *
 * @param ring Ring; NULL = prázdný obraz.
 * @return Obraz splňující invarianty st_IOW_RING_SNAP (nesouvislé hodnoty
 *         přečtené uprostřed zápisu emu vlákna se oříznou).
 */
st_IOW_RING_SNAP iow_ring_snap_read(const st_IO_HISTORY_RING *ring);

/**
 * @brief Událost obrazu podle logického indexu.
 *
 * @param snap Obraz; nesmí být NULL.
 * @param idx  Logický index (0 = nejstarší).
 * @return Událost v poli ringu, nebo NULL pro idx >= count.
 */
const st_IO_HISTORY_EVENT *iow_ring_snap_event(const st_IOW_RING_SNAP *snap, size_t idx);

/**
 * @brief Jsou dvě události totožné (všechna pole kromě výplně)?
 * @param a První událost; NULL = false.
 * @param b Druhá událost; NULL = false.
 * @return true = stejný snímek, čítač T-stavů, port, PC, hodnota, příznaky, řádek a sloupec rastru.
 */
bool iow_event_same(const st_IO_HISTORY_EVENT *a, const st_IO_HISTORY_EVENT *b);

/**
 * @brief Poloha ringu historie v pořadových číslech okna.
 *
 * Invarianty (po iow_ring_pos_update()): `valid` je true, `end_seq >= count`,
 * nejstarší událost obrazu má seq `end_seq - count`, nejnovější
 * `end_seq - 1`; `has_newest` právě když `count > 0` a `newest` je pak
 * kopie nejnovější události.
 */
struct st_IOW_RING_POS {
    bool valid;                        /**< struktura byla aspoň jednou naplněna */
    const st_IO_HISTORY_EVENT *events; /**< pole ringu při posledním čtení (jen k porovnání adresy) */
    size_t capacity;                   /**< kapacita při posledním čtení */
    size_t head;                       /**< místo zápisu při posledním čtení */
    size_t count;                      /**< počet událostí při posledním čtení */
    uint64_t end_seq;                  /**< seq příští události (o jedna za nejnovější) */
    bool has_newest;                   /**< `newest` je platná */
    st_IO_HISTORY_EVENT newest;        /**< kopie nejnovější události posledního čtení */
};

/**
 * @brief Přepočítá polohu ringu z obrazu přečteného v tomto snímku.
 *
 * Počet událostí zapsaných od minulého volání se bere z posunu místa zápisu
 * (modulo kapacita). Pořadová čísla začnou znovu od počtu událostí, když:
 * jde o první volání; změnila se kapacita nebo pole ringu; počet událostí
 * klesl (vyprázdnění); u ringu, který ještě nepřetekl, nesouhlasí přírůstek
 * počtu s posunem zápisu; nejnovější událost minulého volání neleží tam,
 * kde by po spočítaném posunu měla (ring mezitím přetekl celý).
 *
 * @param pos  Poloha; nesmí být NULL.
 * @param snap Obraz ringu z tohoto snímku; nesmí být NULL.
 * @return true = pořadová čísla z minulého volání už neplatí: výběr
 *         a seznamy v seq je třeba zahodit.
 * @post Platí invarianty st_IOW_RING_POS.
 */
bool iow_ring_pos_update(st_IOW_RING_POS *pos, const st_IOW_RING_SNAP *snap);

#endif /* IO_WINDOW_LOGIC_H */
