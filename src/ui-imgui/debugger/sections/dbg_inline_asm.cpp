/*
 * dbg_inline_asm.cpp — Modální dialog Inline Assembleru
 *
 * PŘEHLED
 * =======
 * Modální popup dialog uvnitř debugger okna pro editaci Z80 instrukcí.
 * Umožňuje zadat adresu a instrukci, zkompilovat ji a zapsat do paměti.
 *
 * LAYOUT (formulář ui_form, patička ui_dialog_footer_*)
 * =====================================================
 *
 *  ┌─── Inline Assembler ──────────────── X ─┐
 *  │  Address (hex)   [0012]                  │
 *  │  Instruction     [______________________]│
 *  │                  nápověda                │
 *  │  ─────────────────────────────────────── │
 *  │           [Help]  [Cancel]  [Apply]      │
 *  └─────────────────────────────────────────┘
 *
 * Esc zavře dialog (ne okno pod ním). Enter v poli adresy přesune fokus do
 * pole instrukce, Enter v poli instrukce = Apply.
 *
 * NÁPOVĚDA
 * ========
 * Modální popup vnořený v dialogu. Texty jsou přeložené (zápisy čísel,
 * značky operandů a seznam instrukcí ne); zavírá ji Esc, tlačítko Close
 * i křížek (rozhodnutí 7 dávky 12), dialog pod ní zůstane otevřený.
 *
 * ----------------------------- License -------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * ---------------------------------------------------------------------------
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "libs/imgui/imgui.h"
#include "i18n.h"
#include "debugger/debugger.h"
#include "debugger/inline_asm.h"
#include "debugger/symbols/sym_db.h"

#include "dbg_inline_asm.h"
#include "../debugger_state.h"
#include "../dbgapi_helpers.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_table_tool.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>


/*
 * Lokální stav inline assembler dialogu.
 */
static struct {
    bool open;                 /* Má se otevřít popup (one-shot) */
    bool just_opened;          /* One-shot: nastavit focus na instrukční pole */
    uint16_t addr;             /* Aktuální adresa */
    char addr_buf[5];          /* "0012" + '\0' */
    char instr_buf[IASM_MNEMONICS_MAXLEN + 1]; /* Textové pole instrukce */
    bool select_all_instr;     /* One-shot: AutoSelectAll na instrukčním poli */
    char error[160];           /* Hláška o nezapsané instrukci v patičce; "" = žádná (S9 Z2) */
} s_iasm;

/* Zpožděný přesun focusu z addr do instrukce (Enter v addr) */
static bool s_pending_focus_instr = false;

/* Stav help popupu */
static bool s_help_open = false;
static bool s_help_should_stay = false;

/* Pozice kurzoru v okamžiku otevření IASM dialogu - dialog se zobrazí
 * blízko klikajícího řádku (= ne na zapamatované pozici z minula).
 * Stejný pattern jako dbg_focus_to. */
static ImVec2 s_iasm_open_mouse_pos = ImVec2(0.0f, 0.0f);
static bool s_iasm_have_open_mouse_pos = false;

/* Pozice kurzoru pro IASM Help dialog - zachycená při OpenPopup. */
static ImVec2 s_iasm_help_open_mouse_pos = ImVec2(0.0f, 0.0f);
static bool s_iasm_help_have_open_mouse_pos = false;


static void update_addr_buf(uint16_t addr)
{
    s_iasm.addr = addr;
    snprintf(s_iasm.addr_buf, sizeof(s_iasm.addr_buf), "%04X", addr);
}


/*
 * Z80 registry, podmínky, mnemoniky a další rezervovaná slova IASM,
 * která NESMĚJÍ být přepsána symbolem stejného jména. Porovnání je
 * case-insensitive (text instrukce IASM normalizuje na uppercase).
 *
 * Účel: pokud uživatel definuje user-label se stejným jménem jako registr
 * (např. label "A"), preserveme registr - parser pak instrukci přeloží
 * korektně. Symbol s tímto jménem je v IASM kontextu prakticky nepoužitelný,
 * což akceptujeme (= konflikt vyřeší přejmenováním labelu).
 */
static const char *const IASM_RESERVED_TOKENS[] = {
    /* 8b registry */
    "A", "B", "C", "D", "E", "H", "L", "F", "I", "R",
    /* 16b registry + alternativy */
    "AF", "BC", "DE", "HL", "IX", "IY", "SP", "PC",
    "IXH", "IXL", "IYH", "IYL", "HX", "LX", "XH", "XL", "HY", "LY", "YH", "YL",
    /* podmínky (NZ/Z/NC/C/PO/PE/P/M) - C/Z se kryjí s registry/flag, OK */
    "NZ", "NC", "PO", "PE", "M", "P",
    /* mnemoniky a operandy které IASM bere jako literál */
    "LD", "ADD", "ADC", "SUB", "SBC", "AND", "OR", "XOR", "CP", "INC", "DEC",
    "JP", "JR", "CALL", "RET", "RETI", "RETN", "RST", "DJNZ",
    "PUSH", "POP", "EX", "EXX", "LDI", "LDIR", "LDD", "LDDR",
    "CPI", "CPIR", "CPD", "CPDR", "OUTI", "OTIR", "OUTD", "OTDR",
    "INI", "INIR", "IND", "INDR", "DAA", "CPL", "NEG", "CCF", "SCF",
    "NOP", "HALT", "DI", "EI", "IM", "IN", "OUT",
    "RLCA", "RRCA", "RLA", "RRA", "RLD", "RRD",
    "RLC", "RRC", "RL", "RR", "SLA", "SRA", "SLL", "SL1", "SRL",
    "BIT", "SET", "RES",
    NULL
};


/**
 * @brief Vrátí true pokud token je rezervované IASM slovo (case-insensitive).
 */
static bool iasm_is_reserved_token(const char *token, size_t len)
{
    for (int i = 0; IASM_RESERVED_TOKENS[i] != NULL; i++)
    {
        const char *r = IASM_RESERVED_TOKENS[i];
        if (strlen(r) != len) continue;
        bool match = true;
        for (size_t k = 0; k < len; k++)
        {
            char a = (char)toupper((unsigned char)token[k]);
            char b = r[k];
            if (a != b) { match = false; break; }
        };
        if (match) return true;
    };
    return false;
}


/**
 * @brief Pre-pass: nahradí symbolické identifikátory jejich hex hodnotou.
 *
 * Projede vstupní text a pro každý souvislý token tvořený písmeny / číslicemi
 * / underscore zkusí lookup v sym_db (case-sensitive, mimo rezervovaná slova).
 * Pokud najde, nahradí token za "#XXXX" (hash hex prefix - IASM ho parsuje
 * jako hex literál).
 *
 * Adresa symbolu se ořeže na 16 bitů (sym_db může držet 32-bit physical
 * adresy ve V1.5 - pro inline assembler IASM má 16 bit).
 *
 * Výstup se zapíše do out_buf. Pokud se nevejde, vrátí false (bez chyby
 * volání pokračuje s původním textem). Pokud žádný symbol nebyl nahrazen,
 * out_buf obsahuje kopii src.
 *
 * @param[in]  src     vstupní text (např. "CALL MAIN_LOOP")
 * @param[out] out_buf cílový buffer (alespoň out_size bajtů)
 * @param[in]  out_size velikost out_buf
 * @return počet provedených substitucí (>= 0), nebo -1 při chybě bufferu
 */
static int iasm_preprocess_symbols(const char *src, char *out_buf, size_t out_size)
{
    if (!src || !out_buf || out_size == 0) return -1;
    size_t out_pos = 0;
    int substitutions = 0;
    size_t i = 0;
    size_t src_len = strlen(src);

    while (i < src_len)
    {
        unsigned char c = (unsigned char)src[i];

        /* Začátek tokenu identifikátoru: písmeno nebo '_' */
        if (isalpha(c) || c == '_')
        {
            size_t start = i;
            while (i < src_len)
            {
                unsigned char cc = (unsigned char)src[i];
                if (isalnum(cc) || cc == '_') i++;
                else break;
            };
            size_t tok_len = i - start;

            /* Není rezervované slovo? Zkusit sym_db. */
            if (!iasm_is_reserved_token(&src[start], tok_len))
            {
                /* Vytvoříme NUL-terminated kopii tokenu pro lookup. */
                char token[64];
                if (tok_len < sizeof(token))
                {
                    memcpy(token, &src[start], tok_len);
                    token[tok_len] = '\0';
                    const st_SYMBOL *sym = sym_db_lookup_by_name(token);
                    if (sym)
                    {
                        /* Nahrazení tokenu za "#XXXX" (4-hex 16-bit). */
                        char hexbuf[8];
                        snprintf(hexbuf, sizeof(hexbuf), "#%04X",
                                 (unsigned)(sym->addr & 0xFFFF));
                        size_t hex_len = strlen(hexbuf);
                        if (out_pos + hex_len + 1 > out_size) return -1;
                        memcpy(&out_buf[out_pos], hexbuf, hex_len);
                        out_pos += hex_len;
                        substitutions++;
                        continue;
                    };
                };
            };

            /* Token nebyl nahrazen - zkopírujeme jak je. */
            if (out_pos + tok_len + 1 > out_size) return -1;
            memcpy(&out_buf[out_pos], &src[start], tok_len);
            out_pos += tok_len;
        }
        else
        {
            /* Ostatní znaky (mezery, oddělovače, číslice mimo identifier) */
            if (out_pos + 2 > out_size) return -1;
            out_buf[out_pos++] = src[i];
            i++;
        };
    };

    if (out_pos + 1 > out_size) return -1;
    out_buf[out_pos] = '\0';
    return substitutions;
}


/**
 * @brief Přeloží instrukci z pole a zapíše ji do paměti; po úspěchu posune adresu za ni.
 *
 * Před vlastní kompilací proběhne pre-pass přes sym_db: každý identifikátor
 * který odpovídá symbolu se nahradí jeho 16-bit hex hodnotou (#XXXX).
 * Tím IASM library vidí už standardní hex literál a zbytek parseru
 * (registry, oddělovače, instrukční šablony) zůstává beze změny.
 *
 * Zápis se ověří zpětným čtením (jako výplň a zápis bajtu v Memory Browseru,
 * S6 Z3): ROM a nepřipojené adresy bajty zahodí, jádro přesto hlásí úspěch.
 * Bajt, který se nezměnil, ačkoli měl, se počítá jako nezapsaný; dřív dialog
 * posunul adresu jako po úspěchu a nic neohlásil (S9 Z2). Nezapsaný bajt
 * nebo selhání příkazu: hláška v patičce dialogu (s_iasm.error), adresa
 * i instrukce v poli zůstanou a fokus se vrátí do pole instrukce (Enter
 * pole opustil). Selže-li čtení před zápisem, zápis se neověří
 * (chování před ověřováním).
 *
 * @return true = instrukce zapsaná, adresa posunutá; false = chyba překladu
 *         (hlásí ji debugger_iasm_assemble_line() oknem chyby) nebo zápis
 *         nedopadl (hláška v patičce), dialog zůstane beze změny.
 * @post Při úspěchu je s_iasm.error prázdná a pole instrukce prázdné.
 */
static bool apply_instruction(void)
{
    uint16_t addr = (uint16_t)debuger_hextext_to_uint32(s_iasm.addr_buf);

    /* Pre-pass: substituce symbolů. Pokud cíl nepasuje do bufferu (= velmi
     * dlouhé jméno), fallback na původní text - IASM error message bude
     * srozumitelný (Invalid instruction). */
    char preprocessed[IASM_MNEMONICS_MAXLEN * 2 + 1];
    const char *to_assemble = s_iasm.instr_buf;
    if (iasm_preprocess_symbols(s_iasm.instr_buf, preprocessed,
                                 sizeof(preprocessed)) >= 0)
    {
        to_assemble = preprocessed;
    };

    st_IASMBIN compiled;
    unsigned num_bytes = debugger_iasm_assemble_line(addr, to_assemble, &compiled);

    if (num_bytes == 0)
        return false;
    if (num_bytes > IASM_MAX_INS_BYTES)
        num_bytes = IASM_MAX_INS_BYTES;

    /* Obsah před zápisem pro ověření; když čtení selže, zápis se neověří. */
    uint8_t before[IASM_MAX_INS_BYTES];
    const bool verify = dbg_ui_mem_read(addr, before, (uint16_t)num_bytes);

    /* Bloková zápis přes dbgapi CMD_MEM_WRITE - dispatcher přepošle
     * na debugger_memory_write_byte() v EMU vlákně, takže banking +
     * CDL flag jsou zachované. Auto refresh on edit + VRAM touch
     * detekce probíhá uvnitř debugger_memory_write_byte(). */
    if (!dbg_ui_mem_write((uint16_t)addr, compiled.byte, (uint16_t)num_bytes))
    {
        snprintf(s_iasm.error, sizeof(s_iasm.error), _("Write failed at 0x%04X, the instruction was not written"), (unsigned)addr);
        s_iasm.just_opened = true; /* Enter pole opustil: fokus zpět do pole instrukce */
        return false;
    };

    dbg_refresh_request();

    /* Zpětné čtení: bajt, který se nezměnil, ačkoli měl, paměť nepřijala. */
    uint8_t after[IASM_MAX_INS_BYTES];
    if (verify && dbg_ui_mem_read(addr, after, (uint16_t)num_bytes))
    {
        unsigned rejected = 0;
        uint16_t first_rejected = addr;
        bool changed = false;
        for (unsigned i = 0; i < num_bytes; i++)
        {
            if (after[i] != before[i])
                changed = true;
            if (after[i] == before[i] && before[i] != compiled.byte[i])
            {
                if (rejected == 0) first_rejected = (uint16_t)(addr + i);
                rejected++;
            };
        };
        if (rejected > 0 && !changed)
        {
            snprintf(s_iasm.error, sizeof(s_iasm.error), _("0x%04X is read-only memory, nothing written"), (unsigned)first_rejected);
            s_iasm.just_opened = true;
            return false;
        };
        if (rejected > 0)
        {
            snprintf(s_iasm.error, sizeof(s_iasm.error), _("%u of %u bytes written, 0x%04X is read-only memory"),
                     num_bytes - rejected, num_bytes, (unsigned)first_rejected);
            s_iasm.just_opened = true;
            return false;
        };
    };

    /* Advance */
    s_iasm.error[0] = '\0';
    update_addr_buf((uint16_t)(addr + num_bytes));
    s_iasm.instr_buf[0] = '\0';
    s_iasm.just_opened = true;
    s_iasm.select_all_instr = false;

    return true;
}


/**
 * @brief Dvousloupcová tabulka nápovědy: značka (neproporcionálně) a přeložený popis.
 * @param id    ID tabulky.
 * @param keys  Značky (zápis čísla nebo operandu, nepřekládá se).
 * @param texts Přeložené popisy.
 * @param n     Počet řádků.
 */
static void help_key_table(const char *id, const char *const *keys, const char *const *texts, int n)
{
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingFixedFit))
        return;
    ImGui::TableSetupColumn("##key", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("##text", ImGuiTableColumnFlags_WidthStretch);
    for (int i = 0; i < n; i++)
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        {
            UiMonoFontScope mono;
            ImGui::TextUnformatted(keys[i]);
        }
        ImGui::TableNextColumn();
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(texts[i]);
        ImGui::PopTextWrapPos();
    };
    ImGui::EndTable();
}


/*
 * render_help_modal - modální nápověda vnořená v dialogu Inline Assembler.
 *
 * Zavírá ji Esc, tlačítko Close i křížek v titulku (dřív záměrně jen
 * křížek; rozhodnutí 7 dávky 12). Esc zavře jen nápovědu: klávesa se zamkne
 * (ui_modal_consume_keys()), takže dialog Inline Assembler pod ní zůstane
 * otevřený. Texty jsou přeložené; zápisy čísel, značky operandů a seznam
 * instrukcí se nepřekládají.
 */
static void render_help_modal(void)
{
    /* Otevření (z Help tlačítka) */
    if (s_help_open)
    {
        ImGui::OpenPopup("###iasm_help");
        s_help_open = false;
        s_help_should_stay = true;
    };

    ImGui::SetNextWindowSize(ui_px2(400, 480), ImGuiCond_FirstUseEver);

    /* Pozice dialogu při Appearing = u kurzoru. */
    if (s_iasm_help_have_open_mouse_pos)
    {
        ImGui::SetNextWindowPos(s_iasm_help_open_mouse_pos, ImGuiCond_Appearing);
        s_iasm_help_have_open_mouse_pos = false;
    };

    char title[160];
    snprintf(title, sizeof(title), "%s###iasm_help", _("Z80 Inline Assembler Help"));
    if (!ImGui::BeginPopupModal(title, &s_help_should_stay, ImGuiWindowFlags_NoSavedSettings))
    {
        return;
    };
    ui_layout_push();

    bool close = ImGui::IsKeyPressed(ImGuiKey_Escape, false);

    /* Obsah v rolovací oblasti nad patičkou (linka, mezery a tlačítko) */
    const float footer_h = ui_px(UI_GROUP_GAP) * 2.0f + ui_border_px() + ui_px(UI_CONTROL_H);
    if (ImGui::BeginChild("##iasm_help_content", ImVec2(0.0f, -footer_h),
                           ImGuiChildFlags_None, ImGuiWindowFlags_None))
    {
        /* === Zápis čísel === */
        ImGui::SeparatorText(_("Numbers"));
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(_("The line assembler accepts numbers in several bases; the base is given by a prefix:"));
        ImGui::PopTextWrapPos();
        {
            static const char *const keys[3] = { "0x...", "#...", "%..." };
            const char *texts[3] = { _("hexadecimal (0x0, 0x1234, 0xDEad)"), _("hexadecimal (#0, #12aB, #beeF)"),
                                     /* xgettext:no-c-format */
                                     _("binary (%0, %1010, %11111111)") };
            help_key_table("##iasm_help_numbers", keys, texts, 3);
        }
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(_("A number without a prefix is decimal; when a letter A to F follows right after it, "
                                 "the number is read as hexadecimal."));
        ImGui::PopTextWrapPos();
        ImGui::Spacing();

        /* === Podporované instrukce === */
        ImGui::SeparatorText(_("Supported Z80 instructions"));
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(_("Operands of an instruction are marked in the list by a special character:"));
        ImGui::PopTextWrapPos();
        {
            static const char *const keys[4] = { "#", "@", "$", "%" };
            const char *texts[4] = { _("8-bit value 0 ... 255"), _("16-bit value 0 ... 65535"),
                                     _("8-bit signed value -128 ... +127"),
                                     _("16-bit address; the assembler converts it to an offset relative to the current row") };
            help_key_table("##iasm_help_operands", keys, texts, 4);
        }
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        /* === Kompletní abecední seznam Z80 instrukcí === */
        static const char *const instructions[] = {
            "A:", "",
            "  ADC A,(HL)", "  ADC A,A", "  ADC A,B", "  ADC A,C",
            "  ADC A,D", "  ADC A,E", "  ADC A,H", "  ADC A,IXH",
            "  ADC A,IXL", "  ADC A,IYH", "  ADC A,IYL", "  ADC A,L",
            "  ADC HL,BC", "  ADC HL,DE", "  ADC HL,HL", "  ADC HL,SP",
            "  ADC A,#", "  ADC A,(IX+$)", "  ADC A,(IY+$)",
            "  ADD A,(HL)", "  ADD A,A", "  ADD A,B", "  ADD A,C",
            "  ADD A,D", "  ADD A,E", "  ADD A,H", "  ADD A,IXH",
            "  ADD A,IXL", "  ADD A,IYH", "  ADD A,IYL", "  ADD A,L",
            "  ADD HL,BC", "  ADD HL,DE", "  ADD HL,HL", "  ADD HL,SP",
            "  ADD IX,BC", "  ADD IX,DE", "  ADD IX,IX", "  ADD IX,SP",
            "  ADD IY,BC", "  ADD IY,DE", "  ADD IY,IY", "  ADD IY,SP",
            "  ADD A,#", "  ADD A,(IX+$)", "  ADD A,(IY+$)",
            "  AND (HL)", "  AND A", "  AND B", "  AND C", "  AND D",
            "  AND E", "  AND H", "  AND IXH", "  AND IXL",
            "  AND IYH", "  AND IYL", "  AND L",
            "  AND #", "  AND (IX+$)", "  AND (IY+$)",
            "",
            "B:", "",
            "  BIT 0..7,r", "  BIT 0..7,(HL)",
            "  BIT 0..7,(IX+$)", "  BIT 0..7,(IY+$)",
            "",
            "C:", "",
            "  CALL @", "  CALL C,@", "  CALL M,@", "  CALL NC,@",
            "  CALL NZ,@", "  CALL P,@", "  CALL PE,@", "  CALL PO,@",
            "  CALL Z,@",
            "  CCF",
            "  CP (HL)", "  CP A", "  CP B", "  CP C", "  CP D",
            "  CP E", "  CP H", "  CP IXH", "  CP IXL",
            "  CP IYH", "  CP IYL", "  CP L",
            "  CP #", "  CP (IX+$)", "  CP (IY+$)",
            "  CPD", "  CPDR", "  CPI", "  CPIR", "  CPL",
            "",
            "D:", "",
            "  DAA",
            "  DEC (HL)", "  DEC A", "  DEC B", "  DEC BC", "  DEC C",
            "  DEC D", "  DEC DE", "  DEC E", "  DEC H", "  DEC HL",
            "  DEC IX", "  DEC IXH", "  DEC IXL",
            "  DEC IY", "  DEC IYH", "  DEC IYL",
            "  DEC L", "  DEC SP",
            "  DEC (IX+$)", "  DEC (IY+$)",
            "  DI", "  DJNZ %",
            "",
            "E:", "",
            "  EI",
            "  EX AF,AF'", "  EX DE,HL", "  EX (SP),HL",
            "  EX (SP),IX", "  EX (SP),IY",
            "  EXX",
            "",
            "H:", "",
            "  HALT",
            "",
            "I:", "",
            "  IM 0", "  IM 1", "  IM 2",
            "  IN A,(#)", "  IN B,(C)", "  IN C,(C)", "  IN D,(C)",
            "  IN E,(C)", "  IN H,(C)", "  IN L,(C)",
            "  INC (HL)", "  INC A", "  INC B", "  INC BC", "  INC C",
            "  INC D", "  INC DE", "  INC E", "  INC H", "  INC HL",
            "  INC IX", "  INC IXH", "  INC IXL",
            "  INC IY", "  INC IYH", "  INC IYL",
            "  INC L", "  INC SP",
            "  INC (IX+$)", "  INC (IY+$)",
            "  IND", "  INDR", "  INI", "  INIR",
            "",
            "J:", "",
            "  JP @", "  JP C,@", "  JP M,@", "  JP NC,@",
            "  JP NZ,@", "  JP P,@", "  JP PE,@", "  JP PO,@",
            "  JP Z,@",
            "  JP (HL)", "  JP (IX)", "  JP (IY)",
            "  JR %", "  JR C,%", "  JR NC,%", "  JR NZ,%", "  JR Z,%",
            "",
            "L:", "",
            "  LD r,r", "  LD r,#", "  LD r,(HL)",
            "  LD r,(IX+$)", "  LD r,(IY+$)",
            "  LD (HL),r", "  LD (HL),#",
            "  LD (IX+$),r", "  LD (IX+$),#",
            "  LD (IY+$),r", "  LD (IY+$),#",
            "  LD A,(BC)", "  LD A,(DE)", "  LD A,(@)",
            "  LD (BC),A", "  LD (DE),A", "  LD (@),A",
            "  LD rr,@", "  LD IX,@", "  LD IY,@",
            "  LD SP,HL", "  LD SP,IX", "  LD SP,IY",
            "  LD (@),rr", "  LD rr,(@)",
            "  LD (@),IX", "  LD IX,(@)",
            "  LD (@),IY", "  LD IY,(@)",
            "  LD A,I", "  LD A,R", "  LD I,A", "  LD R,A",
            "  LDD", "  LDDR", "  LDI", "  LDIR",
            "",
            "N:", "",
            "  NEG", "  NOP",
            "",
            "O:", "",
            "  OR (HL)", "  OR A", "  OR B", "  OR C", "  OR D",
            "  OR E", "  OR H", "  OR IXH", "  OR IXL",
            "  OR IYH", "  OR IYL", "  OR L",
            "  OR #", "  OR (IX+$)", "  OR (IY+$)",
            "  OTDR", "  OTIR",
            "  OUT (#),A", "  OUT (C),A", "  OUT (C),B", "  OUT (C),C",
            "  OUT (C),D", "  OUT (C),E", "  OUT (C),H", "  OUT (C),L",
            "  OUTD", "  OUTI",
            "",
            "P:", "",
            "  POP AF", "  POP BC", "  POP DE", "  POP HL",
            "  POP IX", "  POP IY",
            "  PUSH AF", "  PUSH BC", "  PUSH DE", "  PUSH HL",
            "  PUSH IX", "  PUSH IY",
            "",
            "R:", "",
            "  RES 0..7,r", "  RES 0..7,(HL)",
            "  RES 0..7,(IX+$)", "  RES 0..7,(IY+$)",
            "  RET", "  RET C", "  RET M", "  RET NC", "  RET NZ",
            "  RET P", "  RET PE", "  RET PO", "  RET Z",
            "  RETI", "  RETN",
            "  RL (HL)", "  RL A", "  RL B", "  RL C", "  RL D",
            "  RL E", "  RL H", "  RL L",
            "  RL (IX+$)", "  RL (IY+$)",
            "  RLA",
            "  RLC (HL)", "  RLC A", "  RLC B", "  RLC C", "  RLC D",
            "  RLC E", "  RLC H", "  RLC L",
            "  RLC (IX+$)", "  RLC (IY+$)",
            "  RLCA", "  RLD",
            "  RR (HL)", "  RR A", "  RR B", "  RR C", "  RR D",
            "  RR E", "  RR H", "  RR L",
            "  RR (IX+$)", "  RR (IY+$)",
            "  RRA",
            "  RRC (HL)", "  RRC A", "  RRC B", "  RRC C", "  RRC D",
            "  RRC E", "  RRC H", "  RRC L",
            "  RRC (IX+$)", "  RRC (IY+$)",
            "  RRCA", "  RRD",
            "  RST 0", "  RST 8", "  RST #10", "  RST #18",
            "  RST #20", "  RST #28", "  RST #30", "  RST #38",
            "",
            "S:", "",
            "  SBC A,(HL)", "  SBC A,A", "  SBC A,B", "  SBC A,C",
            "  SBC A,D", "  SBC A,E", "  SBC A,H", "  SBC A,L",
            "  SBC HL,BC", "  SBC HL,DE", "  SBC HL,HL", "  SBC HL,SP",
            "  SBC A,#", "  SBC A,(IX+$)", "  SBC A,(IY+$)",
            "  SCF",
            "  SET 0..7,r", "  SET 0..7,(HL)",
            "  SET 0..7,(IX+$)", "  SET 0..7,(IY+$)",
            "  SLA (HL)", "  SLA A", "  SLA B", "  SLA C", "  SLA D",
            "  SLA E", "  SLA H", "  SLA L",
            "  SLA (IX+$)", "  SLA (IY+$)",
            "  SRA (HL)", "  SRA A", "  SRA B", "  SRA C", "  SRA D",
            "  SRA E", "  SRA H", "  SRA L",
            "  SRA (IX+$)", "  SRA (IY+$)",
            "  SRL (HL)", "  SRL A", "  SRL B", "  SRL C", "  SRL D",
            "  SRL E", "  SRL H", "  SRL L",
            "  SRL (IX+$)", "  SRL (IY+$)",
            "  SUB (HL)", "  SUB A", "  SUB B", "  SUB C", "  SUB D",
            "  SUB E", "  SUB H", "  SUB L",
            "  SUB #", "  SUB (IX+$)", "  SUB (IY+$)",
            "",
            "X:", "",
            "  XOR (HL)", "  XOR A", "  XOR B", "  XOR C", "  XOR D",
            "  XOR E", "  XOR H", "  XOR L",
            "  XOR #", "  XOR (IX+$)", "  XOR (IY+$)",
        };

        /* Seznam instrukcí neproporcionálním písmem; písmena oddílů akcentem (token, ne barva natvrdo) */
        UiMonoFontScope mono;
        for (int i = 0; i < IM_ARRAYSIZE(instructions); i++)
        {
            const char *line = instructions[i];

            /* Prázdný řádek → vertikální mezera mezi sekcemi */
            if (line[0] == '\0')
            {
                ImGui::Spacing();
                continue;
            };

            /* Písmeno sekce (A:, B:, ...) — zvýrazněné barvou */
            if (line[0] != ' ' && line[1] == ':')
            {
                ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_ACCENT));
                ImGui::TextUnformatted(line);
                ImGui::PopStyleColor();
            }
            else
            {
                ImGui::TextUnformatted(line);
            };
        };
    };
    ImGui::EndChild();

    /* Patička: Close (hlavní; Enter i Esc zavírají) */
    const char *close_lbl = _L("Close##iasm_help");
    const char *buttons[1] = { close_lbl };
    ui_dialog_footer_begin(NULL, buttons, 1);
    if (ui_dialog_footer_button(close_lbl, UI_BUTTON_PRIMARY))
        close = true;
    ui_test_mark("dbg.iasm_help_close");
    ui_dialog_footer_end();

    if (close)
    {
        s_help_should_stay = false;
        ui_modal_consume_keys();
        ImGui::CloseCurrentPopup();
    };
    ui_layout_pop();
    ImGui::EndPopup();
}


void dbg_iasm_open(uint16_t addr, const char *mnemonic, char first_char, IasmOpenMode mode)
{
    s_iasm.open = true;
    s_iasm.just_opened = true;
    s_iasm.error[0] = '\0';
    s_pending_focus_instr = false;
    update_addr_buf(addr);

    /* Zachytíme pozici myši - dialog se zobrazí u kurzoru. Bez platné polohy
     * myši (kurzor mimo okna aplikace) se poloha nenastaví a modál ImGui
     * postaví na střed. */
    s_iasm_open_mouse_pos = ImGui::GetMousePos();
    s_iasm_have_open_mouse_pos = ImGui::IsMousePosValid(&s_iasm_open_mouse_pos);

    switch (mode)
    {
        case IASM_OPEN_DOUBLECLICK:
            if (mnemonic && mnemonic[0] != '\0')
            {
                strncpy(s_iasm.instr_buf, mnemonic, IASM_MNEMONICS_MAXLEN);
                s_iasm.instr_buf[IASM_MNEMONICS_MAXLEN] = '\0';
            }
            else
            {
                s_iasm.instr_buf[0] = '\0';
            };
            s_iasm.select_all_instr = true;
            break;

        case IASM_OPEN_TYPING:
            s_iasm.instr_buf[0] = first_char;
            s_iasm.instr_buf[1] = '\0';
            s_iasm.select_all_instr = false;
            break;
    };
}


/**
 * @brief Řádky formuláře dialogu Inline Assembler: adresa a instrukce s nápovědou.
 *
 * Enter v poli adresy přesune fokus do pole instrukce (až v příštím snímku,
 * aby týž Enter nepotvrdil instrukci); Enter v poli instrukce ji přeloží
 * a zapíše (apply_instruction()), adresa se posune za ni.
 *
 * @param labels         Popisky řádků (adresa, instrukce), přeložené.
 * @param addr_w         Šířka pole adresy v px.
 * @param instr_w        Šířka pole instrukce v px.
 * @param do_focus_instr true = v tomto snímku dát fokus poli instrukce (po Enter v adrese).
 * @pre Mezi ui_form_begin() a ui_form_end() dialogu Inline Assembler.
 */
static void iasm_form_rows(const char *const *labels, float addr_w, float instr_w, bool do_focus_instr)
{
    ui_form_row(labels[0]);

    /* Addr input — Enter přesune focus do instrukčního pole */
    ImGui::SetNextItemWidth(addr_w);
    bool addr_enter;
    {
        UiMonoFontScope mono;
        addr_enter = ImGui::InputText("##iasm_addr", s_iasm.addr_buf, sizeof(s_iasm.addr_buf),
                                      ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_CharsUppercase
                                      | ImGuiInputTextFlags_EnterReturnsTrue);
    }
    /* hláška o nezapsané instrukci platí pro zadání, při kterém vznikla */
    if (ImGui::IsItemEdited())
        s_iasm.error[0] = '\0';
    ui_test_mark("dbg.iasm_addr");

    if (addr_enter)
    {
        /* Zpožděný přesun focusu — zpracuje se PŘÍŠTÍ frame,
         * aby Enter z addr nespustil Apply v instrukčním poli */
        s_pending_focus_instr = true;
    };

    ui_form_row(labels[1]);

    /* Focus management — nastavení focusu na instrukční pole */
    if (s_iasm.just_opened)
    {
        ImGui::SetKeyboardFocusHere();
        s_iasm.just_opened = false;
    }
    else if (do_focus_instr)
    {
        /* Focus z Enter v addr (zpožděný o 1 frame) — select all */
        ImGui::SetKeyboardFocusHere();
        s_iasm.select_all_instr = true;
    };

    ImGuiInputTextFlags instr_flags = ImGuiInputTextFlags_EnterReturnsTrue;
    if (s_iasm.select_all_instr)
    {
        instr_flags |= ImGuiInputTextFlags_AutoSelectAll;
        s_iasm.select_all_instr = false;
    };

    /* Instrukční pole - pevná šířka (s AutoResize nelze použít -FLT_MIN) */
    ImGui::SetNextItemWidth(instr_w);
    bool instr_enter;
    {
        UiMonoFontScope mono;
        instr_enter = ImGui::InputText("##iasm_instr", s_iasm.instr_buf, sizeof(s_iasm.instr_buf), instr_flags);
    }
    if (ImGui::IsItemEdited())
        s_iasm.error[0] = '\0';
    ui_test_mark("dbg.iasm_instr");

    /* Enter v instrukčním poli → Apply */
    if (instr_enter)
    {
        apply_instruction();
    };
    ui_form_hint(_("Enter writes the instruction to memory and moves to the next address. "
                   "Symbol names are replaced by their address."));
}


void dbg_iasm_render(void)
{
    if (s_iasm.open)
    {
        ImGui::OpenPopup("###dbg_iasm");
        s_iasm.open = false;
    };

    /* Pozice dialogu při Appearing = u kurzoru zachycený v open(). */
    if (s_iasm_have_open_mouse_pos)
    {
        ImGui::SetNextWindowPos(s_iasm_open_mouse_pos, ImGuiCond_Appearing);
        s_iasm_have_open_mouse_pos = false;
    };

    /*
     * AlwaysAutoResize - dialog se přizpůsobí obsahu (pole mají pevné
     * šířky, formulář se nerozpíná do dostupné šířky).
     */
    char title[128];
    snprintf(title, sizeof(title), "%s###dbg_iasm", _("Inline Assembler"));
    static bool s_iasm_popup_open = true;
    s_iasm_popup_open = true;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
    if (!ImGui::BeginPopupModal(title, &s_iasm_popup_open,
                                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
    {
        ImGui::PopStyleVar();
        return;
    };

    if (!s_iasm_popup_open)
    {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        ImGui::PopStyleVar();
        return;
    };
    ui_layout_push();

    /* Esc zavře jen tento dialog (ne okno pod ním), a jen když není
     * otevřená nápověda (tu zavře Esc sama, render_help_modal()). */
    bool close = ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsPopupOpen("###iasm_help");

    /*
     * Formulář:
     *   Address (hex)   [0012]
     *   Instruction     [______________________]
     *                   nápověda
     *   ─────────────────────────────────────────
     *            [Help]  [Cancel]  [Apply]
     */
    /* Zachycení pending focus z předchozího framu (Enter v addr) */
    bool do_focus_instr = s_pending_focus_instr;
    s_pending_focus_instr = false;

    const char *labels[2] = { _("Address (hex)"), _("Instruction") };
    float addr_w;
    {
        UiMonoFontScope mono;
        addr_w = ceilf(ImGui::CalcTextSize("0000").x + 2.0f * ui_px(UI_CONTROL_PAD_X));
    }
    const float instr_w = ui_px(220.0f);
    /* modál s automatickou velikostí: šířku obsahu (popisky bez zalomení + pole) dá rozpěrka,
     * jinak by formulář dostal jen dosavadní šířku okna a popisky by se zalamovaly */
    ImGui::Dummy(ImVec2(ui_px(ui_form_fit_window_width(0.0f, labels, 2, instr_w) - 2.0f * UI_WINDOW_PAD), 0.0f));
    ui_form_set_next_control_need(instr_w);
    if (ui_form_begin("dbg_iasm_form", labels, 2))
    {
        iasm_form_rows(labels, addr_w, instr_w, do_focus_instr);
        ui_form_end();
    };

    /* Patička: Help, Cancel, Apply (hlavní). Enter v polích má vlastní
     * význam (přesun do instrukce, Apply), patička ho proto nebere.
     * Vlevo hláška o nezapsané instrukci (S9 Z2). */
    const char *help_lbl = _L("Help##iasm");
    const char *cancel_lbl = _L("Cancel##iasm");
    const char *apply_lbl = _L("Apply##iasm");
    const char *buttons[3] = { help_lbl, cancel_lbl, apply_lbl };
    ui_dialog_footer_begin_error(s_iasm.error[0] ? s_iasm.error : NULL, buttons, 3);
    if (ui_dialog_footer_button(help_lbl, UI_BUTTON_DEFAULT))
    {
        s_help_open = true;
        /* Zachytíme pozici myši - help dialog se zobrazí u kurzoru. */
        s_iasm_help_open_mouse_pos = ImGui::GetMousePos();
        s_iasm_help_have_open_mouse_pos = true;
    };
    ui_test_mark("dbg.iasm_help");
    if (ui_dialog_footer_button(cancel_lbl, UI_BUTTON_DEFAULT))
    {
        close = true;
    };
    ui_test_mark("dbg.iasm_cancel");
    if (ui_dialog_footer_button(apply_lbl, UI_BUTTON_PRIMARY))
    {
        apply_instruction();
    };
    ui_test_mark("dbg.iasm_apply");
    ui_dialog_footer_end();

    /* Vnořená modální nápověda */
    render_help_modal();

    if (close)
    {
        ui_modal_consume_keys();
        ImGui::CloseCurrentPopup();
    };
    ui_layout_pop();
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}


void dbg_iasm_request_help(void)
{
    s_help_open = true;
}


const char *dbg_iasm_error_text(void)
{
    return s_iasm.error;
}


#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
