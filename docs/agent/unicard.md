---
title: Unicard card over MCP
description: The Unicard card of the MZ-800 / MZ-700 / MZ-1500 over MCP - connect and disconnect (`emu_periph_attach` / `_detach` with kind "unicard"), firmware identifiers, how the manager loads (Quick Disk loader, SROM loader of 0.37 with the ROM Disk `ROMDISK/state` = UNICARD, hiding an empty floppy drive A with `UNICARD/fdc_hide_empty`), the remote key queue of firmware 0.37 (`emu_unicard_rkey`, RKEY 9Ch, 64 codes), the card network (cable `UNICARD/net_cable`, rules `UNICARD/net_profile` / `net_allow` / `net_deny`, event `unicard.network_blocked`, DHCP, what the card sends on its own, NTP, offline mode `MZ800EMU_UNICARD_NET`), input recording, snapshots and step back of the card, the SD free space reserve `UNICARD/sd_min_free_mb`.
---
# Unicard card over MCP

The Unicard is an expansion card with an SD card (a directory of the host
computer in the emulator), a file API for programs on the MZ (ports 50h to
53h) and its own drives. The emulator emulates each card firmware as a
separate module; the user documentation is `docs/en/devices/unicard.md`.

## Connect, disconnect, firmware

| Call | Effect |
|------|--------|
| `emu_periph_attach(kind="unicard")` | connects the card like the menu item Unicard Connected; `type` in the answer = firmware id; `warning` when the card refused its RAM disk image because another medium writes to the file, or its RAM disk keeps changes in memory only (`ramdisk` and `unicard_ramdisk_refused` in `emu_media_state`, `emulator://docs/error_handling`) |
| `emu_periph_detach(kind="unicard")` | disconnects the card; drives, Quick Disk and RAM disk get the images from the settings back; a Quick Disk the card took gets the connection and type from before (`emu_get_periph_qd`), also after a snapshot load gave the drive to the card, even to a card that was already connected (then the state from before the load) |

Firmware ids: `uc1-rev60` (MZ-800, the default there), `uc3-0.37` (MZ-800),
`uc3-0.26` (MZ-700, MZ-1500). MCP does not select the firmware; it comes
from the menu or the INI (`[UNICARD] firmware`). A connection that waits for
the SD card runtime mismatch dialog returns an error. A build without any
firmware module for the machine (CMake `MZ_UNICARD_FW_<ID>=OFF`) has no card:
`emu_periph_attach(kind="unicard")` returns the error of a peripheral that is
not in the build, the INI keeps `connected`, a snapshot stores the card as
disconnected.

## Loading the manager

| Setting | After an MZ reset |
|---------|-------------------|
| default (all firmware; `ROMDISK/state` not UNICARD) | the Quick Disk is the Unicard loader (`emu_get_periph_qd` `type` = `unicard`); the IPL waits for a key, `Q` loads the manager (`emu_input_send_keys` with `["Q"]` after about 50 frames); without the MZ-1R18 RAM disk the IPL reads the Quick Disk at once. With 0.37 the loader `unicard/mzfloader.mzq` is `UC3SROM037`: the code at 1200h reads `unicard/mzfloader.cfg` |
| `emu_settings_set(key="ROMDISK/state", value="UNICARD")` and `emu_settings_set(key="UNICARD/fdc_hide_empty", value="true")` (INI `[ROMDISK] state = UNICARD`, `[UNICARD] fdc_hide_empty = 1`), firmware 0.37 only, drive A of the managed FDC empty | like the real card: the card presents a RAM disk with the loader on F8h/F9h (needs the MZ-1R18 RAM disk, the default) and the IPL starts it at 1200h without a key; the Quick Disk stays MZ-1F11 as set |

The two options are independent. `ROMDISK/state` = UNICARD (MZ-800 only,
`emulator://docs/romdisk`) lets the card serve its loader on 0F8h,
0F9h and 0A8h, 0A9h; without it the card does not touch these ports.
`UNICARD/fdc_hide_empty` makes the card hide an empty drive A of the managed
FDC (or drive A with `unicard/fd0disabled.cfg` on the SD) from the IPL;
without it the IPL finds the FDC, tries the floppy and stops in its menu
(press `Q` there). Without an FDC the first option alone is enough. Both
apply at the next MZ reset or card connection; while an input recording or
playback runs `emu_settings_set` refuses them. `UNICARD/boot_srom` is an
older alias of `ROMDISK/state` = UNICARD (it does not set
`fdc_hide_empty`). An older INI with `[UNICARD] boot_srom = 1` and no
`[ROMDISK] state` starts with both options on. A snapshot carries both
options and the values in force until the next reset; snapshots and
recordings without them (older versions) run as when they were made: with
firmware 0.37 `fdc_hide_empty` is on (older versions always hid drive A),
and the ROM Disk is UNICARD when `boot_srom` was on (or in versions before
that option).

## Remote keys (RKEY 9Ch, firmware uc3-0.37)

A program on the MZ that asks the card for keys reads one code per RKEY
command: `ld a,9Ch` / `out (50h),a` / `in a,(51h)`; 00h = queue empty. Any
other write to the card ports cancels the announcement. The MZ keyboard is
not involved: a program that reads only the keyboard (games, for example) does not
see these codes. On the real card the queue is filled by the card's shell
(`KEY hh ...`, `KEY CLR`); in the emulator by:

```
emu_unicard_rkey(codes=["0x41", "0x42", 13])          # add codes
-> {"cleared": false, "requested": 3, "added": 3, "queued": 3, "capacity": 64, "state_rev": ...}
emu_unicard_rkey(codes=[13], clear=true)               # empty the queue, then add
emu_unicard_rkey()                                     # only the queue state (a read, no state_rev)
```

| Rule | Value |
|------|-------|
| queue length | 64 codes |
| full queue | the rest of `codes` is not taken: `added` < `requested`, send it later |
| reset of the MZ | empties the queue |
| codes | chosen by the program; the card passes them unchanged |
| firmware without the queue | `uc1-rev60`, `uc3-0.26`: error `... has no remote key queue ...` |
| card not connected | error `Unicard is not connected ...` |
| per call | at most 256 codes; each 0..255 (JSON number or hex text, see `numbers`) |

When the codes take effect: in a pause immediately (the program reads them
when it runs again); while running at the next frame boundary. To wait
until the program took them, poll `emu_unicard_rkey()` until `queued` is 0
or watch the program's own state. A call without `codes` and without
`clear` is a read: it changes nothing, is not recorded, does not change
`state_rev` and works in any pause, during playback and in the past of the
step-back history (`expected_state_rev` and `on_history_change` are refused
there). Raw JSONL: `unicard_rkey_status`; `unicard_rkey` itself needs codes
or `clear: true`.

## Wait states and clock (uc3 firmware)

- Port accesses 50h-53h are longer than 11 T (`IN A,(n)` / `OUT (n),A`): 0.37 IN 50h +29.5, IN 51h +33.6,
  OUT 50h +3.0, OUT 51h +23.6 T; 0.26 +20.1 / +22.0 / +2.1 / +18.5 T (measured averages; the emulator gives whole
  T states with a fraction accumulator per kind of access, part of the card state). uc1: no wait states.
- 0.26 on MZ-700 / MZ-1500 lengthens writes to snooped ports: listed ports of CCh-CFh and E0h-E3h, and D2h, D3h,
  D4h, D7h (only with a readable SD) +1 T, E4h-E6h +2 T, F0h-F3h not modelled; 0.26 itself was not measured. See devices/unicard.md, section Wait states of the card.
- Debugger accesses (`emu_io_read`, `emu_io_write`, `port[N]!`) are not lengthened.
- uc1 RTCSETD / RTCSETT (60h / 61h, not implemented up to 2.0.8) set an offset against the host clock; out-of-range
  values add up like in the firmware (31.02.2021 = 03.03.2021), month 0 or above 13 leaves the clock unchanged.
- 0.26 RTCSETD / RTCSETT accept invalid values like the card (e.g. 31.02. counts on to 01.03., 23:59:60 to 23:59:61);
  for exact clock tests record input (`replay_record_start`): the clock then follows emulated time.

## Recording, snapshots, step back

- The insertion is an input of the machine: an input recording stores it as
  `"k":"dbg","cmd":"unicard_rkey","args":{"clear":0|1,"data":"<hex>"}` and the
  playback puts the codes in at the same moment. Like other recorded writes
  it is refused in a pause between frame boundaries while recording (pause
  with `emu_run(frames=N)` or a deadline first). An insertion during
  playback makes the playback `deviated`; a state query (no codes, no
  `clear`) does not.
- The queue is part of a snapshot and of the step-back checkpoints, and of
  the `unicard` part of `emu_machine_hash`.
- The content of the SD card is not in a snapshot or a recording (a warning
  when recording). Exception: the memory of the RAM disk image the card
  attached (`ramdisc.cfg`, blocks not yet written to the SD card included)
  is in a snapshot with `[SNAPSHOT] include_ramdisk = 1` and always in the
  step-back checkpoints; loading restores it only while the same image is
  attached, and the SD card follows the restored memory after the write
  countdown.
- Paths of files, directories, the working directory and the Quick Disk
  image restored from a snapshot must lie inside the SD root (no `..`,
  absolute paths, backslashes); others stay closed. With Read-only SD a
  restored open file is read-only.

## Network (firmware uc3-0.37 and uc3-0.26)

The card's network port is connected to the network of the host: the
emulator opens the TCP connections a program asks for as host sockets and
resolves names with the host resolver. `uc1-rev60` has no network.

| Item | Value |
|------|-------|
| cable | `emu_settings_set(key="UNICARD/net_cable", value="true"/"false")`, INI `[UNICARD] net_cable` (default 1), menu Network > Network cable connected; the card notices it at its next link check (within 1 s) |
| profile | `UNICARD/net_profile` = `internet` (default: public addresses, TCP 80 and 443), `internet_lan` (plus 10/8, 172.16/12, 192.168/16, ports 80 and 443), `custom` (only `net_allow`), `loopback` (127/8, all ports, no system resolver), `all` (all but the fixed bans and `net_deny`), `off` (no socket, no lookup; the cable still decides the link the firmware sees) |
| rules | `UNICARD/net_allow`, `UNICARD/net_deny`: comma separated `target:port`; target IPv4, IPv4/prefix (host bits zero) or `public`; port 1-65535, `lo-hi` or `*`; no names; at most 64 items; deny wins over everything |
| order | cable / `off` -> offline cap (only 127/8) -> fixed bans -> `net_deny` -> `net_allow` -> profile -> rate limit |
| fixed bans | 0.0.0.0/8, 224.0.0.0/4, 240.0.0.0/4 (with 255.255.255.255), documentation networks 192.0.2.0/24, 198.51.100.0/24, 203.0.113.0/24, cloud metadata 169.254.169.254, 169.254.170.2, 100.100.100.200, 168.63.129.16, port 0, the emulator's own MCP port; no rule and not `all` opens them |
| only by rule or `all` | 127.0.0.0/8 (also `loopback`), 100.64.0.0/10, 169.254.0.0/16, 198.18.0.0/15; RFC 1918 also `internet_lan`; "public" = none of the ranges in this table; the host's own interface addresses are not detected (a `net_deny` rule blocks them) |
| names | the system resolver only with `internet`, `internet_lan`, `custom`, `all`; with `internet` / `internet_lan` single-label names and `.local` are not looked up (NXDOMAIN); a resolved address goes through the same check before TCP |
| rate limits | per process: TCP 60 per minute burst 8, system lookups 30 per minute burst 4, failed attempts count, reset / snapshot do not refill; `MZ800EMU_UNICARD_NET_RATE=off` switches them off (all ctest tests) |
| blocked | TCP: as if nobody answered (the card's own connect timeout); lookup: DNS failure; console: first block per target, summary of repeats on a rule change and at exit |
| rule change | effective at once; open connections no longer allowed end without sending pending data (reset), pending lookups fail; while step back replays the past it is applied on return to live |
| migration | `net_allow_loopback = 1` in an old INI becomes `127.0.0.0/8:*` appended to `net_allow` at start, the old key is set to 0 (written when the INI is saved) |
| DHCP (0.37, `DHCP=1` in `unicard/network.cfg`) | virtual server, INI `net_dhcp_ip` (192.168.1.100), `_netmask`, `_gateway`, `_dns`, `_dns2`; `net_dhcp_ip = 0.0.0.0` = no server (static address after five DISCOVERs) |
| sent on its own (0.37) | cloud check 2 s after the network is up and every 60 s: name `CLOUDHOST` (default `api.mzpico.com`), HTTP `GET /list?path=/` on port 80 (STATUS `CLOUD`); with `TIMEZONE` set the name `NTP_SERVER` (default `pool.ntp.org`) is resolved, no packet goes to the time server |
| sent on its own (0.26) | nothing |
| NTP (0.37) | 50 ms after the name resolves the card gets the host UTC (the delay is chosen, not measured) and applies `TIMEZONE` as the card does (years 2025 to 2099); STATUS `NTP` = OFF (no `TIMEZONE`), BAD TIMEZONE, WAIT, SET, KEPT (clock already set), FAIL (4 attempts) |
| `network.cfg` | read at power on of the card, also without the cable (0.26 also `[NETWORK]` of `unicard.cfg`); 0.26 TCPSTATUS shows `TCPADDR` / `TCPPORT` from it |
| 0.26 TCP | as the card: the pcb is stored only after the connection is up (TCPSTATUS byte 0 = 1), TCPOPEN without a link loses a pcb (after 10 such TCPOPENs no TCP until the card powers off), two TCPOPENs in a row leave an orphan whose data go into the same 1 KB buffer, data over 1024 B are lost |
| 0.26 DNS | as the card: a query is sent once (no `dns_tmr`), without a link it stays state 1 for ever; a resolved name is cached until the card powers off; NXDOMAIN = state 3 |

Timing: network facts reach the card only at frame boundaries (at most
20 ms later than on the card); a reply to a call comes at the next frame
boundary at the earliest, even when known at once.

**Offline mode** (scripts, tests): environment variable
`MZ800EMU_UNICARD_NET=offline` - no host socket outside the machine and no
resolver; names only from `MZ800EMU_UNICARD_NET_HOSTS="name=a.b.c.d,..."`
(others are not found, NXDOMAIN), connections only to 127.0.0.0/8 and
only when the rules allow it (`net_allow = 127.0.0.0/8:*` or profile
`loopback`). The emulator's own tests all run offline. Names from the
variable also resolve without offline mode.

**Rules over MCP:** `emu_settings_set` with `UNICARD/net_profile`,
`UNICARD/net_allow`, `UNICARD/net_deny` (text; also while recording input).
An invalid value is refused as a whole with `Invalid value ([UNICARD]
net_allow: invalid item '...': ...); the previous rules stay in effect`
and nothing changes; during playback the error is `The network rules
cannot be changed while an input replay is played.` An invalid rule in the
INI switches the live network off at start (as `off`) and the console names
the key and the item.

**Event `unicard.network_blocked`** (`emu_event_subscribe(["unicard.network_blocked"])`):
`{"op": "tcp"|"dns"|"policy", "ip": "a.b.c.d" (empty for dns), "port": n
(0 for dns), "reason": "...", "profile": "...", "count": n}`. Raised on the
first block of a target at once, on repeats at most once per second;
`count` = blocks of that target (op, ip, port, reason) since start or the
last rule change. `op` `policy` = an open connection ended by a rule change.
`reason`: `off`, `offline`, `address` (not unicast), `documentation`,
`metadata`, `port`, `deny_rule`, `profile_address`, `profile_port`,
`rate_limit`, `dns_name` (single-label or `.local`), `dns_profile`. No
payload and no DNS name in the event. An unplugged cable and a lookup refused
only by offline mode raise no event.

**SD free space reserve:** `UNICARD/sd_min_free_mb` (INI `[UNICARD]
sd_min_free_mb`, MiB, default 1024, 0 = off, at most 1048576; a value out of
range is refused with `Value out of range (expected 0..1048576 MiB)`). All
firmware: a write that would grow a file into the reserve is cut short as on
a full card (a write past the end counts the gap; nothing is written when not
even the gap fits), uc3 extending by seek grows the host file at once and
stops at the reserve, uc1 growing by a length change into the reserve is
refused, overwrite / truncate / delete keep working; the free space is
measured once per at most 256 KiB of growth (space other programs take
meanwhile can shrink the reserve by at most that much); the free space reported to the card (GETFREE,
`f_getfree`) is the space available to the process (Windows
`lpFreeBytesAvailableToCaller`) minus the reserve; a failure to measure with
the reserve on is a disk error.

**Recording, snapshots, step back:**

- An input recording stores every network fact delivered to the card
  (event `unicard_net`, see `replay`); the playback opens no socket and the
  server gets nothing. The cable can be changed while recording (a `link`
  fact), not while playing (`The network cable cannot be plugged in or
  unplugged while an input replay is played.`). The NTP time of 0.37 comes
  from the recording (`rtc_base` and `rtc_utc_offset` in the manifest).
- A snapshot carries the network state of the card, not the host sockets:
  after a load the connections fail like an outage (0.37 TCP state 3,
  0.26 TCPSTATUS byte 0 = 0, the received buffer stays).
- The step-back history is not cut by the network nor by the cable (the
  cable is a `link` fact on the axis). In the past `emu_settings_set` of
  the cable needs `on_history_change: "truncate"` (or
  `emu_history_config(truncate_here=true)` first) like other changes; it
  truncates the history and goes on live. See `time_travel`.
- The `unicard` part of `emu_machine_hash` covers the network state of the
  module, the card clock offset and the NTP state.
