/**
 * @file   event_viewer_logic.h
 * @brief  Logika okna Events bez ImGui: stálá identita události v ringu a seznam viditelných událostí.
 *
 * Ring událostí (emulator/debugger/trace/eventlog.h) se čte logickým
 * indexem (0 = nejstarší). Po zaplnění ringu se s každou novou událostí
 * indexy posunou, takže index není identita události. Okno proto drží
 * výběr, cíl posunu i seznam viditelných řádků v pořadových číslech
 * (dále "seq"): událost má po celou dobu života v ringu stejné seq, novější
 * událost má vyšší. Na index se seq převádí až při čtení ringu.
 *
 * Pořadová čísla okna navazují na čítač ringu `next_seq`, ale nejsou s ním
 * totožná: import ze souboru naplní ring a čítač nechá na nule (počet
 * událostí je pak větší než čítač). st_EVW_RING_POS si proto při změně
 * segmentu ringu spočítá posun, se kterým platí konec = čítač + posun >=
 * počet událostí.
 *
 * Funkce tohoto modulu nečtou globální stav a nevolají ImGui; dají se
 * zkoušet samostatně (tests/ui/test_d9b_events.cpp).
 *
 * @par Vlákna
 * Jen vlákno, které strukturu vlastní (UI vlákno).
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

#ifndef EVENT_VIEWER_LOGIC_H
#define EVENT_VIEWER_LOGIC_H

#include <cstddef>
#include <cstdint>
#include <vector>

/** @brief Hodnota seq, která znamená "žádná událost". */
#define EVW_SEQ_NONE UINT64_MAX

/**
 * @brief Poloha ringu v pořadových číslech okna.
 *
 * Invarianty (po evw_ring_pos_update()): `valid` je true, `end_seq >= count`,
 * nejstarší událost ringu má seq `end_seq - count`, nejnovější `end_seq - 1`.
 */
struct st_EVW_RING_POS {
    bool valid;        /**< struktura byla aspoň jednou naplněna */
    unsigned segment;  /**< segment ringu, ke kterému patří `base` */
    uint64_t base;     /**< posun mezi čítačem ringu a pořadovými čísly okna */
    uint64_t end_seq;  /**< seq příští události (o jedna za nejnovější) */
    size_t count;      /**< počet událostí v ringu */
};

/**
 * @brief Přepočítá polohu ringu ze stavu ringu přečteného v tomto snímku.
 *
 * Při změně segmentu (vyprázdnění, změna kapacity, import) a při prvním
 * volání určí posun `base` tak, aby konec nebyl menší než počet událostí.
 * Když by čítač ringu vyšel pod počet událostí i jindy (stav, který ring
 * mít nemá), posun se přepočítá také.
 *
 * @param pos      Poloha; nesmí být NULL.
 * @param segment  Segment ringu (st_EVENTLOG_RING::segment).
 * @param next_seq Čítač ringu (st_EVENTLOG_RING::next_seq).
 * @param count    Počet událostí v ringu.
 * @return true = pořadová čísla z minulého volání už neplatí (jiný segment
 *         nebo přepočítaný posun): výběr a seznamy v seq je třeba zahodit.
 * @post Platí invarianty st_EVW_RING_POS.
 */
bool evw_ring_pos_update(st_EVW_RING_POS *pos, unsigned segment, uint64_t next_seq, size_t count);

/**
 * @brief Převede pořadové číslo události na logický index v ringu.
 *
 * @param seq     Pořadové číslo; EVW_SEQ_NONE je vždy mimo ring.
 * @param end_seq Seq příští události (st_EVW_RING_POS::end_seq).
 * @param count   Počet událostí v ringu (<= end_seq).
 * @return Index 0 až count - 1 (0 = nejstarší), nebo -1, když událost
 *         v ringu není (už ji přepsala novější, nebo ještě nevznikla).
 */
int64_t evw_seq_to_index(uint64_t seq, uint64_t end_seq, size_t count);

/**
 * @brief Převede logický index v ringu na pořadové číslo události.
 *
 * @param idx     Index (0 = nejstarší).
 * @param end_seq Seq příští události.
 * @param count   Počet událostí v ringu (<= end_seq).
 * @return Pořadové číslo, nebo EVW_SEQ_NONE pro idx >= count.
 */
uint64_t evw_index_to_seq(size_t idx, uint64_t end_seq, size_t count);

/**
 * @brief Vzestupný seznam pořadových čísel s levným odebíráním zepředu.
 *
 * Seznam viditelných řádků tabulky (a řádků jedné skupiny). Nové události
 * se přidávají na konec, události vypadlé z ringu se odebírají zepředu
 * posunem začátku; paměť se zhutní, až je mrtvá část delší než živá.
 *
 * Invarianty: `seqs` je od indexu `head` ostře vzestupné; `head <= seqs.size()`.
 */
struct st_EVW_SEQ_LIST {
    std::vector<uint64_t> seqs; /**< pořadová čísla; platná část začíná na `head` */
    size_t head;                /**< index první platné položky */

    st_EVW_SEQ_LIST() : head(0) {}

    /** @brief Počet položek. */
    size_t size() const { return seqs.size() - head; }
    /** @brief Položka na pozici @p i (0 = nejstarší); @p i musí být menší než size(). */
    uint64_t at(size_t i) const { return seqs[head + i]; }
    /** @brief Vyprázdní seznam (paměť si nechá). */
    void clear()
    {
        seqs.clear();
        head = 0;
    }
    /** @brief Přidá na konec; @p seq musí být větší než poslední položka. */
    void push(uint64_t seq) { seqs.push_back(seq); }

    /**
     * @brief Odebere zepředu položky menší než @p first_seq.
     * @param first_seq Seq nejstarší události, která v ringu zůstala.
     * @return Počet odebraných položek.
     */
    size_t trim(uint64_t first_seq);

    /**
     * @brief Pozice první položky, která není menší než @p seq (binární hledání).
     * @param seq Hledané pořadové číslo.
     * @return Pozice 0 až size() (size() = všechny položky jsou menší).
     */
    size_t lower_bound(uint64_t seq) const;

    /**
     * @brief Pozice položky rovné @p seq.
     * @param seq Hledané pořadové číslo.
     * @return Pozice, nebo -1, když v seznamu není.
     */
    int64_t find(uint64_t seq) const;
};

#endif /* EVENT_VIEWER_LOGIC_H */
