<!--
  Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
  SPDX-License-Identifier: GPL-3.0-or-later
-->

# ZZ9000 command-line tools

The standard installer places `ZZFwUpdate`, `ZZNetStats`, `ZZDiag`,
`ZZNetReady`, `ZZScanlines`, `ZZGamma`, and `aar-run` in `C:`. They update
files on the card, inspect the network and board, gate network startup, set
scanlines and output gamma, and start trusted ARM apps.
`ZZCapture` is an optional diagnostic with its own `ZZCapture.guide`.
The SDK tools, when installed, are documented in `sdk.guide`.

| Tool | What it does |
| --- | --- |
| `ZZFwUpdate` | Installs a firmware release bundle or copies a local file to the card, and restores a saved backup. |
| `ZZNetStats` | Reads SANA-II and firmware receive counters from `ZZ9000Net.device`. |
| `ZZDiag` | Prints board, aperture, USB, video-capture, SD, audio, Ethernet, and scanline diagnostics. |
| `ZZNetReady` | Returns an AmigaDOS status for a boot script that waits for Ethernet negotiation. |
| `ZZScanlines` | Changes the active scandoubler scanline mode and parity. |
| `ZZGamma` | Sets the output gamma filter live, or prints the current gamma. |
| `aar-run` | Loads trusted ARM ELFs through `aar.library`, one claim per instance, and serves their files, console, display, audio and input. Built in the aar repository and shipped with the SDK runtime. |

## ZZFwUpdate: firmware updates

`ZZFwUpdate` transfers a local file to the ZZ9000 microSD card without
removing it. Give it an unpacked firmware release drawer or its `BOOT.bin` to
install the bundle. If a sibling `ZZ9K/` drawer contains valid `NAME.ZZM`
files, it transfers those optional modules first and `BOOT.bin` last:

```text
ZZFwUpdate RAM:zz9000-firmware-v3.0.0-zorro3
ZZFwUpdate RAM:zz9000-firmware-v3.0.0-zorro3/BOOT.bin
```

`ZZ9000.CFG` from a release is never transferred. Firmware that does not
advertise `ZZ_FW_CAP_FWUP_MODULE_DIR` receives `BOOT.bin` only. Switch the
Amiga off and on, then run the same command again to install the optional
modules.

The single-file form takes the card filename from the last component of the
source path. Give a second argument to choose a different filename:

```text
ZZFwUpdate SYS:Storage/zz9000-fw.bin BOOT.bin
```

`ZZFwUpdate` accepts these forms:

| Form | Result |
| --- | --- |
| `ZZFwUpdate <release-drawer-or-BOOT.bin>` | Installs sibling `ZZ9K/*.ZZM` modules first when present, then copies `BOOT.bin` to the root. |
| `ZZFwUpdate <source-file> [dest-name]` | Copies `source-file` to `0:/<dest-name>`. Without `dest-name`, uses the source basename. |
| `ZZFwUpdate RESTORE [name] [-y\|FORCE]` | Promotes the saved backup for `name` to the active file. `name` defaults to `BOOT.bin`; `-y` and `FORCE` skip confirmation. |

`dest-name` and the restore name are either an existing root filename of 1–64
characters from `A-Z`, `a-z`, `0-9`, `.`, `_`, and `-`, or a module target
exactly `ZZ9K/NAME.ZZM`, with an uppercase 1–8 character `NAME` made from
`A-Z`, `0-9`, and `_`. A leading slash, a volume prefix, other directories,
and deeper paths are rejected by the CLI.

During a transfer, it prints the card address, source and destination, then
byte and percentage progress. When the running firmware reports a build id, a
`Firmware build:` line follows the card address with the 12 hex digits of the
source revision the firmware was built from, and ` (modified)` when it was
built from a source tree with local changes. On success it prints the bytes
written and, when measurable, elapsed time and throughput. If a transfer fails
after it starts, the client aborts the temporary card file.

### Transfer verification

Firmware that reports the FWUP CRC check (config query key
`ZZ_CFG_KEY_FWUP_CRC`, registers `ZZ_REG_FWUP_CRC_HI` and `_LO`) verifies
every transfer, and `ZZFwUpdate` starts by printing `Transfer is verified`.
It computes a CRC-32 from the bytes it read from the source file and sends it
with each 16 KB chunk, and the CRC-32 of the complete file with the close
command. The firmware compares both with what it received. Another driver can
overwrite the card's shared I/O buffer while a transfer runs, which is how a
chunk can arrive damaged.

A chunk that fails its check is not written. `ZZFwUpdate` sends it again, up
to three times. If it still fails, or if the check of the complete file
fails, the transfer ends with status `0x000C`, `data damaged on the way to
the card`.
The firmware discards the temporary file and keeps the previous one, so
nothing was installed; run the command again. For a release bundle, the
same check covers each module and `BOOT.bin`, and a failed module stops the
install before `BOOT.bin`. Other errors are not retried.

Firmware without the check verifies nothing. `ZZFwUpdate` prints a note and
transfers without verification, so a damaged chunk would be installed
unnoticed. ZZTop saves `ZZ9000.CFG` through the same protocol, and the same
checks apply to its saves.

### Backups and rollback

Replacing an existing file preserves the previous file under a derived backup
name. For example, replacing `BOOT.bin` saves the previous image as
`BOOT.bak`. Restoring `BOOT.bin` promotes `BOOT.bak`:

```text
ZZFwUpdate RESTORE
```

The command asks for confirmation unless `-y` or `FORCE` is present. It moves
the file being replaced to an internal discard path, which the firmware tries
to clear at the next boot. A restore needs running firmware with FWUP RESTORE
support and a saved backup. It can recover firmware that boots but
misbehaves; if the card no longer boots, restore its microSD card on another
computer.

`ZZFwUpdate` does not restart the card. After installing or restoring
`BOOT.bin`, switch the Amiga off and on to load it. The
[ZZTop Firmware page](../ZZTop/README.md#firmware) uses the same FWUP protocol
and can offer a software restart on supported systems.

## ZZ9000Net.device: networking

`ZZ9000Net.device` in `Devs:Networks/` is the SANA-II Ethernet driver. It
programs the firmware multicast hash filter. The driver adopts the firmware
MAC address, including a `mac` value from `ZZ9000.CFG`; `ENV:ZZ9K_MAC`
overrides that address. `ENV:ZZ9K_INT2`, or `int2 = on` in `ZZ9000.CFG`,
selects INT2 instead of the default INT6.

On Zorro II, a single non-RAW reader copies the payload directly from
the card. RAW reads, frames shared by several readers and Zorro III
still use a Fast RAM buffer when available. Running `ZZNetStats MONITOR`
does not add a reader or disable the direct copy.

The installer offers a DHCP template for Roadshow and AmiNetXDuo. It keeps
an existing `Devs:NetInterfaces/ZZ9000Net` by default. See “Network and
audio” in `ZZ9000Installer.guide` for receive queue settings. For other
stacks, configure `ZZ9000Net.device`, unit 0, in the stack.

### ZZNetStats

`ZZNetStats` opens `ZZ9000Net.device` and prints the SANA-II global counters,
firmware receive status, and any driver special counters. The default device
is `Networks/ZZ9000Net.device`, unit `0`.

```text
ZZNetStats
ZZNetStats DEVICE=Networks/ZZ9000Net.device UNIT=0
ZZNetStats Networks/ZZ9000Net.device 0
```

The accepted arguments are case-sensitive:

| Argument | Meaning |
| --- | --- |
| `DEVICE=<name>` | Device name to open. |
| `UNIT=<n>` | Device unit to open. |
| `<name> [<unit>]` | Positional alternatives for device name and unit. |
| `MONITOR` | Keeps the device open and prints one compact sample until Ctrl-C. |
| `SECS=<n>` | Monitor interval in seconds. The default is `2`; values below `1` become `1`. |

Normal output includes `PacketsReceived`, `PacketsSent`, `BadData`,
`Overruns`, `UnknownTypesReceived`, `Reconfigurations`, and the last-start
time. It also prints `FirmwareRXReady`, `FirmwareRXReserved`,
`FirmwareRXBackpress`, `FirmwareRXDropped`, and `FirmwareRXPauseSent` when
the board is present, plus special statistics supplied by the driver.

If pings time out during uploads to the Amiga, compare `UnknownTypesReceived`
and `FirmwareRXDropped` before and after the transfer. The former can rise
when the stack runs out of queued reads, even if the firmware drops nothing.
It also counts frames of unsupported types and failed copies, so it cannot
identify a lost ping on its own.

Use `MONITOR` before reproducing a network stall and redirect the output to a
local file:

```text
ZZNetStats MONITOR >RAM:netmon.log
```

Each monitor line reports receive and transmit totals, `RxEmptySlot`, the SMB
ACK probe counters, and `FwRdy`. `P445In`, `SrvAck`, `SrvAckUpd`, `P445Out`,
`TxSeq`, and `TxSeqMax` describe only TCP traffic on port 445. `SECS` has no
effect unless `MONITOR` is present. A `?` argument prints the usage text.

## ZZDiag: board diagnostics

`ZZDiag` reads the card registers and prints a diagnostic report. Use it
without arguments for one sample:

```text
ZZDiag
ZZDiag 3 50
```

| Form | Result |
| --- | --- |
| `ZZDiag [samples] [delay_ticks] [capture.ppm]` | Prints `samples` reports, with `delay_ticks` AmigaDOS ticks between reports. Defaults are `1` and `50`. A sample count below `1` becomes `1`; a negative delay becomes `0`. |
| `ZZDiag usb-driver` | Prints diagnostics exported by `zzusbhw.device` only. It does not require a board lookup. |

A normal report identifies the card and Zorro version, reports the negotiated
Zorro II aperture layout where applicable, and prints firmware, USB, SD,
audio, Ethernet, scanline, RTG, and VideoCap registers. When available, it
also prints firmware and `zzusbhw.device` USB diagnostic snapshots and their
recent events.

Give a third positional argument to create a native-capture PPM file:

```text
ZZDiag 1 50 RAM:capture.ppm
```

The capture path requires a Zorro III board. After the optional delay,
`ZZDiag` collects VideoCap probe comparisons when the firmware exposes them,
then writes a binary P6 PPM image at `1280x320`. It prints `CapturePPM` with
the path and written size, or an error if the file cannot be created or
written.

## ZZNetReady: boot-time link check

`ZZNetReady` is for `S:User-Startup`. It checks that a ZZ9000 is present and,
when supported by the firmware, waits for Ethernet negotiation. It does not
need a TCP/IP stack.

```text
ZZNetReady
ZZNetReady TIMEOUT=10 QUIET
```

| Argument | Meaning |
| --- | --- |
| `TIMEOUT=<seconds>` | Maximum time to wait for negotiation. The default is `5`. |
| `QUIET` | Suppresses the status message. |

It returns `0` (`OK`) when the link is ready. Firmware without
`ETH_CONFIG_CAP_LINK_STATE` also gets `0`, so the network starts as it did
before the check existed. It returns `5` (`WARN`) if no card is found, the link
is not ready before the timeout, or AmigaDOS cannot parse the arguments.
`WARN` keeps `S:User-Startup` running under its usual `FAILAT 10` setting.

```text
ZZNetReady QUIET
If WARN
  ; no card or no link - skip the stack this boot
Else
  Run SYS:Network/... ; or your stack's start script
EndIf
```

`ETH_CONFIG_CAP_LINK_STATE` reports that PHY auto-negotiation completed and
the Ethernet MAC initialized since power-on. It is not cleared when the cable
is later removed.

## ZZScanlines: scanlines

`ZZScanlines` changes the active scanline setting of the scandoubler.

```text
ZZScanlines 0
ZZScanlines 1 0
ZZScanlines 2 1
ZZScanlines 3 0
```

| Argument | Values |
| --- | --- |
| `mode` | `0` off, `1` classic, `2` soft, or `3` gradient. |
| `parity` | Optional: `0` for odd dark lines, the default; `1` for even dark lines. |

The command applies the setting immediately and prints the card address and
the selected state. Scanlines operate in AGA scandoubled modes and RTG modes
below 350 lines; they are disabled in interlaced and high-resolution RTG
modes.

`ZZScanlines` does not save settings. To retain them across a power cycle,
write `scanline_mode` and `scanline_parity` to `ZZ9000.CFG`; ZZTop's Save
command writes those keys. The firmware accepts mode values `0`–`3` and
parity values `0`–`1`.

## ZZGamma: output gamma

`ZZGamma` sets the video formatter's output gamma live, or prints the
current setting when called without arguments.

```text
ZZGamma
ZZGamma 1.8
ZZGamma 0.75
ZZGamma OFF
```

| Argument | Values |
| --- | --- |
| `value` | Gamma `0.20`–`5.00` with one or two decimals (`1.8`, `0.75`, `2`). Values above `1.00` brighten, values below `1.00` darken. |
| `OFF` | Returns to `1.00` (identity curve, filter off). |

The command prints the value it reads back, for example `Gamma 1.80`.
When the firmware or the loaded bitstream has no gamma LUT it prints an
explanation and exits with `WARN` (5).

`ZZGamma` changes the live setting only. To keep a value across a power
cycle, write `gamma = 1.80` to `ZZ9000.CFG`, or set it with the **Gamma**
slider on ZZTop's Display page and press Save.

## aar-run: ARM app launcher

`aar-run` is the reference launcher of the AAR standard. The
[aar repository](https://github.com/BlitterStudio/aar) builds it, the firmware
SDK packages it with its icon and manual, and the installer puts the command in
`C:` and `aar.library` in `LIBS:`.

The requirements on the ZZ9000 are in the App runtime section of
`sdk.guide`. Without `aar.library`, or with no platform behind it, `aar-run`
stops with return 20. A claim the platform refuses (memory, translation
tables or shared queue memory) also returns 20 and prints `claim refused:`
with the reason.

Run `Stack 32768` in the launching Shell first. With a stack under 16 KiB,
`aar-run` prints a request for it and returns 10.

The command forms (`MAXMEM`, `HOSTMEM`, `WEIGHT`, `AUDIO`, `SPLASH`,
`STATUS`, `RELEASE`), Workbench ToolTypes, file access below `ROOT`, console, display,
audio, break handling and the other return codes are described in the aar-run
manual: `aar-run.guide` in the manuals drawer, source
[client/run/README.md](https://github.com/BlitterStudio/aar/blob/main/client/run/README.md)
in the aar repository.
