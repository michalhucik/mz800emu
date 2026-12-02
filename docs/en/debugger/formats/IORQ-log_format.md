# IORQ Log - export file format

## What is iorqlog

**iorqlog** is one of the trace-suite subsystems. It logs **all I/O bus
traffic** - every IORQ IN / OUT, plus event types for mapped MREQ and
ghost-bus reads.

Used for I/O pattern analysis, identification of peripheral protocols,
debug of raster effects (mid-frame palette/border changes via port 0xF0
/ 0xCF) and external-tool re-simulation of HW state.

iorqlog is controlled from the menu `Debugger Settings -> Trace Suite ->
IORQ Log`, analogously to cputrack (Off / With Window /
Always + Save on Exit + Max size [MB] + Chunk [MB] + Set directory...).
Basename (name) only via CLI / INI. Persistent in INI section `[TRACE_IORQLOG]`.

## Export directory structure

```
<dir>/
    <name>.json                    # meta + chunks anchor
    <name>.000.bin                 # chunk 0 - per-IORQ events
    <name>.001.bin                 # chunk 1
    ...
```

iorqlog **has no initial state dump** - unlike cputrack, its events
themselves carry all the context (port, value, source addr).

## Per-event record (24 B fixed)

| Offset | Size     | Field                                          |
|--------|----------|------------------------------------------------|
| 0      | 8 B      | pxclk_total (uint64 LE)                        |
| 8      | 4 B      | screens_total (uint32 LE)                      |
| 12     | 4 B      | pxclk_in_screen (uint32 LE)                    |
| 16     | 1 B      | event_type (see below)                         |
| 17     | 1 B      | direction (IN=0 / OUT=1)                       |
| 18     | 2 B      | source_addr (uint16 LE)                        |
| 20     | 2 B      | port_or_addr (uint16 LE)                       |
| 22     | 1 B      | value (uint8)                                  |
| 23     | 1 B      | pulse_duration_pxclk (uint8)                   |

### Fields pxclk_total / screens_total / pxclk_in_screen

Absolute pxCLK timestamp + raster position at the moment the emulator
performs the access. Three redundant values for robustness (the parser
needs no header for conversion):

- `pxclk_total` = total pxCLK count since emulator reset
- `screens_total` = number of fully rendered screens
- `pxclk_in_screen` = pxCLK inside the current screen
  (0..pxclk_per_screen-1)

Relation: `pxclk_total = screens_total * pxclk_per_screen + pxclk_in_screen`.
On the MZ-800 with the CKSW bit (shortened rows) `pxclk_in_screen` is the
virtual position row * 1136 + column, and the relation with `pxclk_total`
holds only without shortening.

**Which moment of the I/O cycle.** The Z80 core calls the port handler
only after adding the whole I/O machine cycle (4 T) and the wait states
(WAIT). The record time is therefore **the end of the I/O machine cycle**,
not its start. At the same moment the write takes effect in the emulator
(palette, border, memory mapping), and a GDG_BANKING record in the hwlog
has the same time.

| Instruction | Where the I/O machine cycle ends |
|-------------|----------------------------------|
| `IN A,(n)`, `OUT (n),A`, `IN r,(C)`, `OUT (C),r` | end of the instruction (the I/O cycle is the last one) |
| `INI`, `IND`, `INIR`, `INDR` | T13 of the instruction; a memory write (3 T) follows it, in a repeating iteration of `INIR`, `INDR` another 5 T |
| `OUTI`, `OUTD`, `OTIR`, `OTDR` | T16, end of the instruction; in a repeating iteration of `OTIR`, `OTDR` another 5 T follow it |

The machine cycle order of `INI` and the like is (4, 5, 4, 3): the input
right after the second M1, then the memory write (measured on an MZ-800;
Zilog UM0080 gives 4, 5, 3, 4). `OUTI` and the like have (4, 5, 3, 4): a
memory read, then the output. A repeating iteration ends with one more
5 T machine cycle.

Example: `OUT (0E0h),A` (11 T) starts at 660 px, the record has 715 px
(end of the instruction), the I/O machine cycle starts at 715 - 4 * 5 =
695 px. In general the start of the I/O machine cycle is
`pxclk_total - (4 + WAIT) * cpu_divider`, with WAIT from the field
`pulse_duration_pxclk` (below).

For `MREQ_MAPPED` the time is the end of the memory cycle in which the
CPU reads or writes the register.

### Field event_type

| Value | Symbol | Description |
|-------|--------|-------------|
| `0` | `IORQLOG_EVENT_IORQ` | Standard IORQ on a mapped I/O port (= it was serviced by some chip). |
| `1` | `IORQLOG_EVENT_MREQ_MAPPED` | MREQ on a memory-mapped port (0xE000-0xE008 in MZ-700 mode with upper ROM mapped). |
| `2` | `IORQLOG_EVENT_IORQ_UNCONNECTED` | IORQ for which no chip drives the data -> "bus ghost" value from the bus latch. On the MZ-800 this includes `IN (0E0h)` and `IN (0E1h)`, which have a side effect (see below). |

**`IN (0E0h)` and `IN (0E1h)` on the MZ-800:** nothing drives the read
(it returns the bus ghost, type 2), but it switches the memory mapping:
0E0h connects the VRAM, 0E1h disconnects it. Type 2 records therefore
cannot be dropped as "reads of a free port". The hwlog writes GDG_BANKING
only for `OUT` to 0E0h to 0E6h and the hwlog initial state does not
contain the memory map, so the mapping cannot be rebuilt from the hwlog
alone; these iorqlog records are needed too.

### Field direction

| Value | Symbol | Description |
|-------|--------|-------------|
| `0` | `IORQLOG_DIR_IN` | CPU IN = read from a port (Z80 instructions `IN A,(n)`, `IN r,(C)`, `INI`, `IND`, `INIR`, `INDR`). |
| `1` | `IORQLOG_DIR_OUT` | CPU OUT = write to a port (Z80 instructions `OUT (n),A`, `OUT (C),r`, `OUTI`, `OUTD`, `OTIR`, `OTDR`). |

### Field source_addr

Address of the instruction that originated the I/O operation. **The
semantics depend on event_type:**

| event_type | source_addr | Reason |
|------------|-------------|--------|
| `IORQ` | regBC (Z80 BC register) | Z80 IORQ with BC on the address bus (8255 PA, CTC ch select, ...). Full 16-bit addressing via IN/OUT (C),r instructions; for IN/OUT (n),A, the low byte is `n` and the high byte is `A`. |
| `MREQ_MAPPED` | regPC (Z80 PC register) | MREQ has on the bus the PC of the instruction performing the access. |
| `IORQ_UNCONNECTED` | regBC | Same as IORQ. |

This dual interpretation is specific to Sharp MZ - it allows
distinguishing whether the access was a real IORQ or a memory-mapped
register access.

### Field port_or_addr

Target port (for IORQ) or target address (for MREQ_MAPPED).

- For `IORQ` / `IORQ_UNCONNECTED`: 16-bit port, but Sharp MZ-800/700/1500
  actually uses only 8-bit (low byte). For 8-bit IN/OUT, `port_or_addr
  = 0x00<port>`. For MZ-800 with GDG 16-bit addressing, `port_or_addr
  = <high>:<low>` (e.g. `0x06CF` = GDG BORDER).
- For `MREQ_MAPPED`: full 16-bit memory address (typically 0xE000-0xE008
  in MZ-700 mode).

### Field value

Byte read (IN) or written (OUT). For **IORQ_UNCONNECTED IN** it is the
"ghost" value from the bus latch (the last byte that went over the data
bus; for `IN A,(n)` the operand `n`).

### Field pulse_duration_pxclk

Length of the /IORQ pulse in pxCLK: 2.5 T without waiting plus the wait
states (WAIT) added by this I/O cycle:

`pulse_duration_pxclk = floor(5 * cpu_divider / 2) + WAIT * cpu_divider`,
saturated at 255.

| Platform | `cpu_divider` | Without WAIT |
|----------|---------------|--------------|
| MZ-800, MZ-700 PAL | 5 | 12 |
| MZ-700 NTSC, MZ-1500 | 4 | 10 |

On the MZ-800 every I/O without waiting has 12; a write to the PSG (0F2h)
waits 19 to 34 T, giving 107 to 182. The number of wait states:
`WAIT = (pulse_duration_pxclk - floor(5 * cpu_divider / 2)) / cpu_divider`
(at 255 the real WAIT may be larger). The length of 2.5 T corresponds to
the /IORQ pulse of 12.5 px measured on the MZ-800 for an `OUT` without
waiting. `MREQ_MAPPED` records have 0 (no /IORQ pulse).

## Manifest `<name>.json`

```json
{
  "subsys": "iorqlog",
  "platform": "MZ-800",
  "pxclk_freq": 17734475,
  "cpu_divider": 5,
  "pxclk_per_screen": 354432,
  "truncated": false,
  "truncated_reason": "",
  "chunks": [
    { "index": 0, "file": "iorqlog.000.bin", "bytes": 67108824,
      "start_pxclk": 0, "start_cpuclk": 0, "start_screens": 0 }
  ],
  "subsys_header": {
    "start_pxclk": 0,
    "start_pxclk_in_screen": 0,
    "start_screens": 0,
    "start_cpuclk": 0,
    "event_record_size": 24
  }
}
```

iorqlog has a **simpler meta than cputrack** - no initial state dump.
Events are self-contained (each carries pxclk timestamp, source addr,
port, value).

The `chunks[i]` anchor is preserved by convention (= fast seek), but
the parser does not need it for iorqlog (the timestamp is in every
event).

## Coverage

iorqlog emits **all three event types**:

- **`IORQ`** - active in both architectures (mz800 + mz1500).
- **`MREQ_MAPPED`**:
  - **MZ-1500** maps E000-E008 natively without conditions (PIO8255 /
    CTC8253 / GDG status chips are always there)
  - **MZ-800** maps E000-E008 only in MZ-700 mode (DMD bit 3 = 1) with
    the upper ROM mapped (ROM_E000) **and NOT in Prohibited state**
    (= otherwise it is either the upper ROM, mapped ports area "off"
    0xFF in 800 native, or the last byte on the bus in Prohibited - no
    chip access happens)
  - Read side: nothing drives $E009-$E00F in 700 mode, the read returns
    the last byte on the data bus (for a data read the last byte of the
    instruction; measured on the MZ-800) - MREQ_MAPPED event does NOT fire
  - Filtered to real CPU instr (not debug browser or load operations)
- **`IORQ_UNCONNECTED`** - ghost reads on unmapped ports are detected
  by checking whether no chip access recognized the port (= retval
  from the bus latch).

`pulse_duration_pxclk` carries the length of the /IORQ pulse including
WAIT (see the field above).

## Usage

### From the UI

`Debugger Settings -> Trace Suite -> IORQ Log`. Same UX pattern as the
other trace-suite subsystems.

### Loading data in Python (example)

```python
import json, struct
from pathlib import Path

def load_iorqlog(meta_path):
    meta_path = Path(meta_path)
    meta = json.loads(meta_path.read_text())
    base_dir = meta_path.parent

    events = []
    for chunk in meta["chunks"]:
        data = (base_dir / chunk["file"]).read_bytes()
        n_events = chunk["bytes"] // 24
        for i in range(n_events):
            o = i * 24
            pxclk     = struct.unpack_from("<Q", data, o + 0)[0]
            screens   = struct.unpack_from("<I", data, o + 8)[0]
            px_in_scr = struct.unpack_from("<I", data, o + 12)[0]
            evtype    = data[o + 16]
            direction = data[o + 17]
            src_addr  = struct.unpack_from("<H", data, o + 18)[0]
            port      = struct.unpack_from("<H", data, o + 20)[0]
            value     = data[o + 22]
            pulse     = data[o + 23]
            events.append((pxclk, screens, px_in_scr, evtype, direction,
                           src_addr, port, value, pulse))
    return meta, events

meta, events = load_iorqlog("./trace-suite/iorqlog.json")
# Example: all writes to port 0xF0 (GDG palette/border)
palette_writes = [e for e in events if e[3] == 0 and e[4] == 1 and e[6] == 0xF0]
```

## Hot path

The iorqlog hook is activated on OUT/IN via the debugger callback swap.
If no debugger / trace subsystem is active, dispatch goes through the
vanilla path (zero overhead).

The console message `[trace-suite] iorqlog: chunk N swap to disk (XX B)`
notifies about a flush.

