# tests/libs/cpu_z80/CMakeLists.txt
# Standalone test - mzlib_cpu_z80 + Unity (zadny emu core).
#
# Pokriva IFF1/IFF2 change callback (z80_set_iff_change) - V17+ debugger
# BP event cpu:iff1_change source pripravy. Viz emu-experiments/
# z80-iff1-hook/README.md.

mz_add_test(cpu_z80_iff_change
    TYPE     STANDALONE
    SOURCES  test_iff_change.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Pokriva cpu_ctrl_event_cb (HALT enter/exit + RST nn) - event-viewer
# mutant Vlna 1 Commit 4. Viz emu-experiments/event-viewer/README.md.
mz_add_test(cpu_z80_cpu_ctrl_event
    TYPE     STANDALONE
    SOURCES  test_cpu_ctrl_event.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Pokriva call_cb / ret_cb (CALL / RET dispatch hook) - callstack mutant
# Faze 1A. Viz emu-experiments/callstack/README.md.
mz_add_test(cpu_z80_call_ret_hooks
    TYPE     STANDALONE
    SOURCES  test_call_ret_hooks.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Pokriva EI-delay v per-step variante jadra (regrese v2.0.2 - hra Gun Runner).
# INT po EI se smi prijmout az po nasledujici instrukci; jinak "EI; LD SP,nn"
# pushne na stary zasobnik a poskodi pamet. Viz emu-experiments/gun-runner/.
mz_add_test(cpu_z80_ei_delay
    TYPE     STANDALONE
    SOURCES  test_ei_delay.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# P/V po LD A,I a LD A,R při přijetí přerušení hned na konci instrukce
# (UM0080; změřeno na MZ-800, emu-experiments z80-redcode/hwtest/), hlavně
# externí obsluha přerušení emulátoru MZ.
mz_add_test(cpu_z80_ld_a_ir_int
    TYPE     STANDALONE
    SOURCES  test_ld_a_ir_int.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Hranice instrukcí v dávce z80_execute proti z80_step: odklad po EI,
# žádost z callbacku, post_step po instrukci, WAIT z post_step jednou
# (emu-experiments z80-redcode, body 3 a 4).
mz_add_test(cpu_z80_batch_boundary
    TYPE     STANDALONE
    SOURCES  test_batch_boundary.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Zdroj vektoru maskovaného přerušení: explicitní z80_irq (i 00h) proti
# čtení ze sběrnice z80_int (emu-experiments z80-redcode, bod 6).
mz_add_test(cpu_z80_int_vector_source
    TYPE     STANDALONE
    SOURCES  test_int_vector_source.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Přijetí v IM 0 s libovolnou instrukcí z vektoru: opkódy ze zdroje
# přerušení, operandy z adresy PC bez zvýšení PC, řetěz DD/FD bez konce
# (emu-experiments z80-redcode, bod 8, měření hwtest/README-im0.md).
mz_add_test(cpu_z80_im0
    TYPE     STANDALONE
    SOURCES  test_im0.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Pokrývá adresu záznamu tabulky v IM 2 při lichém vektoru: Z80 bit 0 vektoru
# nemaskuje (bod I1 báze mz800emu/02-rozdily-proti-hw.md). Viz
# emu-experiments/im2-vector/.
mz_add_test(cpu_z80_im2_vector
    TYPE     STANDALONE
    SOURCES  test_im2_vector.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Pokriva inkrement R pri opakovanem fetchi HALT a pri prijeti INT/NMI
# (regrese v2.0.2 - loader hry Interkarate desifruje klicem z R po HALT).
# Viz emu-experiments/interkarate-cmt/.
mz_add_test(cpu_z80_r_register
    TYPE     STANDALONE
    SOURCES  test_r_register.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Pokriva navratovou hodnotu z80_step() na hranicich total_cycles 2^31 a 2^32
# (puvodne odecet pres int = signed overflow, UB).
mz_add_test(cpu_z80_step_cycles
    TYPE     STANDALONE
    SOURCES  test_step_cycles.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Pokrývá nulování cpu->op_tstate v z80_reset(). Po resetu nesmí zůstat délka
# poslední instrukce, emulátor op_tstate čte i mimo instrukci (bootstrap MZF,
# ladicí příkazy). Viz emu-experiments/z80-reset-optstate/README.md.
mz_add_test(cpu_z80_reset_state
    TYPE     STANDALONE
    SOURCES  test_reset_state.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Pořadí zápisů na zásobník: PUSH, CALL, RST, přijetí INT (IM 0/1/2) a NMI
# zapisují vyšší bajt dřív (Zilog UM0080), LD (nn),rr nižší dřív.
# Viz emu-experiments/z80-push-order/README.md.
mz_add_test(cpu_z80_push_order
    TYPE     STANDALONE
    SOURCES  test_push_order.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Pořadí čtení 16bitové hodnoty z paměti: LD rr,(nn), POP, RET, RETI
# a EX (SP),HL čtou nižší bajt dřív (Zilog UM0080). Na pořadí záleží
# u čekacích taktů VRAM a u mapovaných portů se stavem.
mz_add_test(cpu_z80_read16_order
    TYPE     STANDALONE
    SOURCES  test_read16_order.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Příznaky v opakující iteraci LDIR/LDDR/CPIR/CPDR/INIR/INDR/OTIR/OTDR
# (YF/XF z adresy instrukce, u INxR/OTxR i PF/HF) podle měření BLKFLAGS
# na MZ-800 a na reálných čipech Z80. Viz emu-experiments/z80-block-flags/.
mz_add_test(cpu_z80_block_repeat
    TYPE     STANDALONE
    SOURCES  test_block_repeat.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Interní registr Q: YF/XF po SCF a CCF = ((Q xor F) or A) and 28h, Q = F po
# instrukci se zápisem příznaků, jinak 0. Krokování, dávka i hranice volání
# musí dát stejný výsledek (program syscheck na MZ-800: 64 shod ze 64).
# Viz emu-experiments/q-register/README.md.
mz_add_test(cpu_z80_q_register
    TYPE     STANDALONE
    SOURCES  test_q_register.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Pokrývá T-stav každého přístupu na sběrnici u každého opkódu podle délek
# M-cyklů Zilog UM0080 (vnitřní takty před přístupem); na MZ-800 ověřeno
# měřením polohy čtení. Viz emu-experiments/z80-mcycle/.
mz_add_test(cpu_z80_mcycle_timing
    TYPE     STANDALONE
    SOURCES  test_mcycle_timing.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Pokrývá T-stav přístupů při přijetí přerušení (NMI, IM 0, IM 1, IM 2) podle
# Zilog UM0080 a čekací takty během přijetí. Viz emu-experiments/z80-intack/.
mz_add_test(cpu_z80_intack_timing
    TYPE     STANDALONE
    SOURCES  test_intack_timing.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Výsledek přijetí INT (int_ack_vector, int_ack_explicit, int_ack_im) nezávislý
# na nové žádosti z callbacku přijetí, čas op_tstate v callbacích přijetí
# (emu-experiments z80-redcode3, nálezy 1 a 3b).
mz_add_test(cpu_z80_int_ack
    TYPE     STANDALONE
    SOURCES  test_int_ack.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)

# Řetěz víc než 64 prefixů DD/FD z paměti zůstane jednou instrukcí: bez
# přijetí přerušení a post_step uvnitř, M1 každého bajtu jednou
# (emu-experiments z80-redcode3, nález 3a).
mz_add_test(cpu_z80_prefix_chain
    TYPE     STANDALONE
    SOURCES  test_prefix_chain.c
    LIBS     mzlib_cpu_z80
    LABELS   "standalone;libs"
)
