---
title: Numbers in tool arguments and results
description: Integer arguments accept hex, binary and octal text as well as JSON numbers; results add <key>_hex next to addresses, registers, ports, values and masks.
---
# Numbers in tool arguments and results

MCP arguments are JSON, and JSON has no hex literal. Converting a hex
address to decimal by hand is error-prone: `0xF633` is `63027`, while
`62515` is `0xF433`. A breakpoint on the wrong address simply never
stops and looks like an emulator bug. So the bundled wrapper
(`mcp_server.py`) accepts numbers as text in the usual notations and
echoes hex next to the numbers that are naturally hex.

## Arguments

Every integer argument of every `emu_*` tool accepts a JSON number (as
before) or a string. The same applies to the integer fields in `values`
of `emu_bp_create_with_init` and `emu_bp_update` (`addr_end`, `port`,
`addr_mask`, `sp_threshold`, `hit_count`, ...); text fields and enum
names there (`name`, `expr`, `type`, `addr_match_mode`, ...) are not
converted.

| Base | Accepted text |
|------|---------------|
| decimal | `"63027"`, `"-5"`; leading zeros stay decimal (`"017"` is 17) |
| hex | `"0xF633"`, `"F633h"`, `"0F633h"`, `"$F633"`, `"#F633"`, `"&HF633"` |
| binary | `"0b1010"`, `"1010b"`, `"%1010"` |
| octal | `"0o17"`, `"17q"`, `"17o"` |

Case does not matter, spaces around the number and a sign (`+`, `-`)
are allowed. The suffix `h` wins over `b` (`"0Bh"` is 11); the suffix
`b` needs the digits 0 and 1 only. Text without a prefix or suffix is
decimal, so `"F633"` is an error, not hex.

Examples:

```
emu_bp_add(addr="0xF633")
emu_run_until_addr(addr="F633h", deadline_frames=500)
emu_mem_read(addr="$D000", length="0x28")
emu_bp_create_with_init(addr="0xC000", fields=["type", "addr_end", "addr_match_mode"],
                        values={"type": 2, "addr_end": "0xC0FF", "addr_match_mode": "RANGE"})
```

A string that is not a number in one of these forms is refused before
the tool runs: the tool result is an error (`isError` true) with
`... validation error ... invalid number 'F633': use decimal 63027, hex
...`; a bad number in `values` gives `{"error": "values.addr_end:
invalid number ..."}`. Nothing is sent to the emulator in either case.

The raw JSONL protocol of the emulator (`--mcp-pipe`, MCP TCP server)
still takes JSON numbers only; the conversion is done by the wrapper.

## Results

Results of all tools add `<key>_hex` right after a non-negative integer
whose key is naturally hex, in nested objects and arrays too:

| Keys | `_hex` digits |
|------|---------------|
| addresses and pointers: `addr`, `addr_end`, `addr_start`, `addr_mask`, `pc`, `PC`, `sp`, `SP`, `return_addr`, `call_site_addr`, `target_addr`, `load_addr`, `exec_addr`, `isr_addr`, `from_addr`, `to_addr`, `vector`, ... | at least 4 (`0x00FF`) |
| 16-bit registers: `AF`, `BC`, `DE`, `HL`, `IX`, `IY`, `WZ`, `IR` and the alternate set (`AF_`, `AF_alt`, ...; `AF_` gets `AF__hex`) | at least 4 |
| `I`, `R`, `port`, `port_mask`, `value`, `mask`, chip registers (`regDMD`, `reg_status`, `control_word`, ...) | at least 2 (`0xCE`, `0x06CF`) |

The decimal field stays unchanged, so existing scripts keep working.
Counts, frame numbers, cycles, IDs and other keys get no `_hex`. A field
the emulator already returns as hex (`addr_hex` of `emu_bp_add`) is not
overwritten.

```
emu_get_registers()   -> {"AF": 4660, "AF_hex": "0x1234", ..., "PC": 61987, "PC_hex": "0xF223", ...}
emu_bp_add(addr="0xF633") -> {"id": 1, "addr": 63027, "addr_hex": "0xF633", "enabled": true, "conflict_id": 0}
```

When a breakpoint or `emu_run_until_addr` does not stop although the
code runs, compare `addr_hex` with the address you meant first.
