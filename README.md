[![CI](https://github.com/BlitterStudio/zz9000-drivers/actions/workflows/ci.yml/badge.svg)](https://github.com/BlitterStudio/zz9000-drivers/actions/workflows/ci.yml)

# ZZ9000 Drivers for AmigaOS

This package installs the AmigaOS drivers, utilities, configuration panels, and
SDK runtime payloads for an MNT ZZ9000 Zorro II or Zorro III card. It is the
Amiga side of the stack. The matching FPGA logic and ARM firmware are in
[zz9000-firmware](https://github.com/BlitterStudio/zz9000-firmware).

Install the firmware, bitstream, SDK payloads, and drivers from the same
release. This matters most on Zorro II, where the drivers and firmware agree on
the card's shared-memory layout before SDK services start.

## Components

| Component | What it provides |
|---|---|
| [Installer](installer/README.md) | The Commodore Installer drawer, release layout, and end-user installation flow. |
| [Picasso96 graphics](#picasso96-graphics) | `ZZ9000.card`, monitor settings, acceleration, hardware VBlank, DPMS, P96 video overlay, and custom modelines. |
| [zzpattern](#testing-pattern-fills) | AmigaOS test for missing or incorrect pattern fills. Available as a separate CI artifact. |
| [Networking](#networking-and-diagnostics) | `ZZ9000Net.device`, the optional `ZZ9000Net` template for Roadshow and AmiNetXDuo, `ZZNetReady`, and `ZZNetStats`. |
| [Board and command-line tools](docs/cli-tools.md) | `ZZDiag`, `ZZFwUpdate`, `ZZScanlines`, `ZZGamma`, and their command-line reference. |
| [ZZCapture](ZZCapture/README.md) | Native-video timing observation and experimental A4000/C28 capture diagnostics. |
| [aar-run](https://github.com/BlitterStudio/aar/blob/main/client/run/README.md) | Shell and Workbench launcher for trusted ARM apps. It is built in the aar repository and ships with the SDK runtime. Each app instance gets its own claim. |
| [ZZ9000AX audio](ahi/README.md) | `zz9000ax.audio`, its AudioModes (software mixing, and hardware mixing of up to 32 channels on the card), and `mhizz9000.library` for PCM playback, recording, and hardware MP3 decoding. |
| [WHDLoad audio](whdload-audio/README.md) | The ZZ9000AX driver for `WHDLoad.Audio`, which plays CDTV and CD32 tracks in WHDLoad 21: WAV, plus FLAC, MP3 and Ogg Vorbis with codec-ring firmware. Built from source; the installer does not include it. |
| [Poseidon USB](usb-poseidon/README.md) | `zzusbhw.device` for the external Poseidon 4.5 USB stack. |
| [SD-card boot](sd-boot/README.md) | `zzsd.device` in `BOOT.bin`, which boots an HDF file from the FAT-formatted microSD card. |
| [ZZTop](ZZTop/README.md) | The `ZZTop` control panel. |
| [SDK runtime payloads](sdk/README.md) | SDK-built `zz9k.library`, `aar.library`, `mpega.library`, `zz9k-picture.datatype`, `zz9k-sound.datatype`, SDK tools, ZZPlay, ZZView, and aar-run. |
| [AmiSSL provider](amissl/README.md) | CPU-specific `amissl_v362.library` (AmiSSL 5.27) and `amissl_v41x.library` (AmiSSL 6.2) builds that offload supported TLS crypto to the ZZ9000. |

## Install from a release

If you already have ZZTop 3.4 or newer, [update online](ZZTop/README.md#updating-online)
to get firmware and matching drivers together or just the drivers.
For a first installation or a manual update:

1. Download `zz9000-drivers-<tag>.lha` from
   [Releases](https://github.com/BlitterStudio/zz9000-drivers/releases).
2. Unpack it on the Amiga.
3. Open `ZZ9000Installer/Install ZZ9000`.
4. Reboot after installing or replacing drivers.

The installer places the drivers, tools, icons, optional Picasso96 settings,
and optional DHCP template. It also installs the SDK runtime. When AmiSSL
5.27 or 6 is installed, it offers the AmiSSL builds for the detected CPU. The
AmiSSL 6 core in the package is built on 6.2 and replaces any installed AmiSSL
6 core. The installer puts the AmigaGuide manuals in the `Docs` drawer
inside `SYS:Utilities/ZZ9000` by default.

ZZTop, ZZPlay and ZZView install in `SYS:Utilities/ZZ9000/`. Each has a
GlowIcon with a four-colour image for older Workbench versions. At the Expert
user level the installer asks for a different parent drawer. Its last question offers
to add that drawer to the command path with a `;BEGIN ZZ9000` block in
`S:User-Startup`. On an upgrade it deletes the old `SYS:Tools/ZZTop` and, after
installing ZZView, removes `C:zz9k-view`.

`ZZTop` runs on AmigaOS 3.0 or newer. It fits screens down to NTSC HighRes
640x200 with an 8-pixel screen font, and PAL HighRes 640x256 with fonts up to
13 pixels. See the [ZZTop manual](ZZTop/README.md) for setup, configuration,
and feature requirements.

## Matched firmware

`ZZ9000.card` 2.17 needs firmware (`BOOT.bin`) 2.9.0 or newer. With older
firmware it shows an alert and does not start. Install the firmware, its
bitstream, `ZZ9000.card`, and the SDK payloads from the same release: the
driver and the firmware must agree on where Picasso96 VRAM ends and
firmware-owned memory begins on Zorro III.

## Picasso96 graphics

Install Picasso96 before running the installer if you want to use it. The
Picasso96 part is optional: when Picasso96 is not found, or you answer No,
the installer skips it and installs everything else. Other RTG systems, such
as PrismRTG, come with their own ZZ9000 driver. For Picasso96, the installer
configures `Devs:Monitors/ZZ9000` with `BOARDTYPE=ZZ9000`,
`FAKENATIVEMODES=No`, and `DISPLAYCHAIN=Yes`. Keep `DISPLAYCHAIN` enabled so
the ZZ9000 can switch the native Amiga signal through its flicker fixer.

With Picasso96 3.7 or newer, use P96Prefs to edit the
[ZZ9000 monitor ToolTypes](installer/README.md#picasso96-monitor-tooltypes).

Set `MASKEDBLITS=On` and `PLANAR2CHUNKY=On` in the P96 Preferences Editor for
hardware-accelerated masked blits and planar conversion. Keep `BLITTER` on and
`SOFTSPRITE` off. `BIGSPRITE` is optional for a larger pointer; `OVERCLOCK`
has no effect, and `BORDERBLANK` affects appearance only. `SYSTEM2SCREENBLITS`
can help on Zorro III; leave it at its default on Zorro II. A program that
requires a planar RTG screen needs `EmulatePlanar=On`.

With firmware 3.0 or newer, the driver honours Picasso96 requests to hide
the hardware pointer even when the screen stays open. With 2.9.x it keeps
the pointer visible during image changes so it doesn't disappear.

On Zorro III the driver sends rectangle coordinates and sizes in pairs.
This saves two bus writes per accelerated fill, invert or copy, and a third
when the driver can send both bitmap pitches together. It needs no setting
and leaves Zorro II unchanged.

If windows tear when you scroll on Zorro III, try
[`ZZ9000-BEAMSYNC=YES`](installer/README.md#picasso96-scrolling).

Picasso96 can wait for the ZZ9000's vertical blank interrupt instead of
polling the card. Software timing remains the default. Before adding
`ZZ9000-VBLANK=YES`, check jumper J4 and read the
[hardware VBlank setup and recovery instructions](installer/README.md#picasso96-hardware-vblank).

Firmware that advertises `ZZ_FW_CAP_CUSTOM_MODE` accepts progressive custom
P96 timings:

- Width 320 to 2560 pixels, a multiple of eight; height at least 200.
- Positive porch and sync values on both axes, and totals no larger than 4095.
- A pixel clock of 25 to 165 MHz that the PLL can produce within 0.5%.
- The same polarity for both syncs, and no doubled-clock or doubled-scan flags.

Test a mode in P96Prefs/Picasso96Mode before saving it. A rejected mode keeps
the last accepted `BoardInfo.ModeInfo` and blocks panning until another mode is
accepted. For a first 960x720 test, use 53.000 MHz; horizontal total 1184,
front porch 48, and sync width 96; vertical total 746, front porch 3, and sync
width 4; with both syncs negative. This gives about 60.00471 Hz. Modes that
match a packaged timing use the fixed preset, including its polarity handling.
`QUIET` is unavailable. `BELOW`, `LEFT-OF`, `RIGHT-OF`, `MONITORWIDTH`, and
`MONITORHEIGHT` place a second graphics board and do not affect a single
ZZ9000.

## Scandoubler output and refresh

ZZTop saves the chosen native-video profile to `ZZ9000.CFG`; it takes effect on
the next power cycle. It offers only profile and refresh pairs that the
installed firmware and bitstream advertise.

| Output | Refresh | `videocap_profile` |
|---|---|---|
| 1280x1024 - full detail | 60Hz | `full_60` |
| 1280x1024 - full detail | Match Amiga | `full_exact` |
| 1920x1080 - centered | 60Hz | `centered_1080p_60` |
| 1920x1080 - centered | 50Hz | `centered_1080p_50` |
| 1920x1080 - centered | Match Amiga (experimental) | `centered_1080p_match` |
| 800x600 / 720x480 - filtered | 60Hz | `filtered_60` |
| 720x576 / 720x480 - filtered | 50Hz PAL, 60Hz NTSC | `filtered_pal` |
| 720x576 / 720x480 - filtered | PAL Amiga clock | `filtered_pal_exact` |
| 720x576 / 720x480 - filtered | NTSC Amiga clock | `filtered_ntsc_exact` |

The centered 60 Hz profile requires firmware capability bit 3; centered 50 Hz
requires bits 3 and 4; `centered_1080p_match` requires bits 3, 4 and 5 and a
matched 2.8 or later stack. `full_exact` uses fixed PAL/NTSC approximations,
not output synchronised to the source. The [ZZTop manual](ZZTop/README.md)
describes picture alignment, sampling controls, and the capability checks for
each mode.

`centered_1080p_60` places unchanged 1280x1024 content at `(320,28)` in a
1920x1080 raster. Its content rectangle is `[320,1600) x [28,1052)`; the
surrounding pixels are black. It uses a 148.5714286 MHz clock and 2200x1125
totals for about 60.02886 Hz. The Zorro III P96 profile also offers a
1920x1080x32 screen mode.

The firmware reads `ZZ9000.CFG` from the microSD-card root at boot. See
[firmware configuration](https://github.com/BlitterStudio/zz9000-firmware/blob/master/docs/configuration.md)
for every key and parser rule. `ENV:` settings and RTG ToolTypes take
precedence over the card file. Remove `ZZ9K_INT2`, `ZZ9K_MAC`,
`ZZ9000-VCAP-800x600`, `ZZ9000-NS-VSYNC[-NTSC]`, `ZZ9000-NO-OFFSCREEN`, and
`ZZ9000-NO-PIP` when moving those settings to the card file.

## Networking and diagnostics

`ZZ9000Net.device` is a SANA-II Ethernet driver and works with any SANA-II
TCP/IP stack, including Roadshow, AmiNetXDuo, Miami DX, and AmiTCP. It programs the
firmware multicast hash filter for joined groups. Several programs can have it
open at once, for example a TCP/IP stack and ShapeShifter's network driver.
Up to eight of them each get their own copy of a received frame of a type they
read. `S2_READORPHAN` requests get the frames that no program reads.

The [issue 348 test build](https://github.com/BlitterStudio/zz9000-drivers/issues/348)
changes the write mode of the four transmit slots on Zorro II. It needs a
68040 or 68060 with a working MMU and `mmu.library` V41 or newer already
in memory. The slots stay cache inhibited. The CPU can start the next write
sooner (nonserialized on a 68040, imprecise on a 68060). The driver skips
the change if the MMU context is busy or the slots do not occupy complete,
writable, cache-inhibited pages in the usual serialized or precise mode.
It leaves pages with private MMU descriptors alone.

The driver restores the mode when the last program closes it. If that fails,
the driver stays resident and retries on the next open. It skips tuning for
that session and retries at close if needed.
Back up `Devs:Networks/ZZ9000Net.device` before testing. To roll back, put
the original file back and reboot.

A stack that passes SANA-II R3's `S2_DMACopyToBuff32` gets a received packet
read from the card straight into its own buffer, when it is the only reader of
that packet and the read is not `SANA2IOF_RAW`. Its `S2_CopyToBuff` function is
not called for such a packet.

`S2_PN_RxSum` is not a SANA-II tag. It is an extension defined by
[PrismNet](https://github.com/lainejones/PrismNet/blob/main/port/include/prismnet/sana2defs.h)
(`TAG_USER + 0x504E0001`), and the driver uses it only for a stack that passes
it together with `S2_DMACopyToBuff32`. After filling the stack's buffer the
driver calls the function with `a0` = the request's `ios2_Data`, `d0` = the
16-bit one's complement sum of the bytes it stored (not inverted) and `d1` =
their count, so the stack need not read the packet again for its TCP or UDP
checksum. Other stacks are not affected.

For Roadshow and AmiNetXDuo, see [network setup](installer/README.md#network-and-audio)
to install the DHCP template or tune the receive queue without replacing
your existing interface file.

`ZZNetReady` reports whether the card is present and Ethernet has negotiated.
`ZZNetStats` reports SANA-II counters and the firmware receive-backlog and drop
registers. `ZZDiag` reports board, firmware, VideoCap, USB, SD, audio, and
Ethernet diagnostics.

`ZZFwUpdate` installs a `BOOT.bin` and, when it has a sibling `ZZ9K/` drawer,
the release's optional `*.ZZM` modules. It sends modules first and `BOOT.bin`
last, leaves the card's own `ZZ9000.CFG` alone, and keeps `BOOT.bak` rollback
images. It requires firmware with the FWUP protocol. When the firmware reports
the CRC check, every chunk and file is verified (see
[transfer verification](docs/cli-tools.md#transfer-verification)). The
[command-line tool manual](docs/cli-tools.md) has the backup and restore
procedure. ZZTop's Firmware page uses the same protocol and can also check
GitHub for a newer firmware release and install the complete bundle.

## Compatibility and status

| Area | Requirement or status |
|---|---|
| Base platform | `m68k-amigaos`, an MNT ZZ9000 Zorro II or Zorro III card, and Picasso96 for RTG graphics. |
| RTG driver | `ZZ9000.card` 2.17 needs firmware 2.9.0 or newer; see [Matched firmware](#matched-firmware). |
| Drawing behind the CPU | On Zorro III, the driver uses the card's drawing queue and batches commands when the firmware supports it. The [installer manual](installer/README.md#picasso96-drawing-behind-the-cpu) covers compatibility and how to turn it off. |
| Zorro II warm reset | `ZZ9000.card` 2.16 writes each blitter register at least once after a reset. Earlier versions could skip a write of 0 and leave a value from before the reset on the card. The fix is in the driver and needs no particular firmware. |
| Zorro III writes | The **Safe**, **Fast** and **Fastest** choice in ZZTop 3.3 needs a Zorro III card whose firmware and bitstream have the `zorro3_write` setting. A bitstream that cannot run **Fastest** selects **Fast**, and firmware that does not know **Fastest** keeps its current level. See [Zorro III writes](ZZTop/README.md#zorro-iii-writes). |
| [HDMI audio](ZZTop/README.md#hdmi-audio) | ZZTop 3.5 adds `hdmi_audio` to the Audio page. Older versions drop the line when they rewrite `ZZ9000.CFG`. |
| [CPU overclock](ZZTop/README.md#cpu-overclock) | Use **Clocks** under **System** in ZZTop. Versions without that page drop `cpu_overclock` when they rewrite `ZZ9000.CFG`. |
| Newer `ZZ9000.CFG` lines | ZZTop 3.3 keeps `zorro3_write`, `cpu_clock` and `rasterix_clock`. The ZZTop in 3.0.0-rc2 and earlier releases removes them when it saves. |
| Video windows (PIP) | `ZZ9000.card` accepts the packed 4:2:2 formats `RGBFB_YUV422CGX`, `RGBFB_YUV422` and `RGBFB_YUV422PC`. On Zorro III with Picasso96 3.7 or newer it also accepts planar 4:2:0 (`RGBFB_YUV420P`), which needs firmware with the same support. See the firmware's [native PIP manual](https://github.com/BlitterStudio/zz9000-firmware/blob/master/docs/native-p96-pip.md). |
| Audio | A ZZ9000AX daughterboard for AHI, MHI, and AX tools. The AHI hardware mixing modes also need firmware that advertises the voice engine and `zz9k.library` revision 42 or newer; see [ZZ9000AX audio](ahi/README.md#hardware-mixing-modes). |
| SD boot | `zzsd.device` is embedded in `BOOT.bin`. CI checks that it stays below the 7424-byte boot-ROM limit. |
| Configuration | Firmware 2.3 or newer reads `ZZ9000.CFG`. |
| Display power management | Picasso96 DPMS needs firmware 2.7 or newer with the matching rebuilt bitstream. |
| USB | Use matching firmware and drivers with USB proxy protocol v2 for interrupt and ISO transfers. The [USB manual](usb-poseidon/README.md) and [qualification matrix](docs/usb-qualification-matrix.md) record tested devices and pending qualification. |
| Zorro II SDK services | Generation 1 supplies a 64 KiB host heap; generation 2 supplies a 16 KiB host heap and reserves 48 KiB for the audio direct ring. The [SDK manual](sdk/README.md) lists supported payloads, PIP limits, fallbacks, and qualification status. |
| App runtime | The [SDK manual](sdk/README.md#app-runtime) lists the board, firmware, and library requirements for `aar-run` and `aar.library`. |
| ZZCapture calibration | `phase`, `check`, `startup`, and `calibrate` are experimental A4000/C28 diagnostics. Follow the [ZZCapture manual](ZZCapture/README.md) before running them. |

## Building and releases

GitHub Actions builds every component with GCC 16 in
`amigadev/crosstools:m68k-amigaos` (pinned by digest in
[`tools/amiga-docker.sh`](tools/amiga-docker.sh)), assembles tag releases, and
checks release contents. Run `make build-all` for the local equivalent. The
[build script](tools/build-all.sh), [CI workflow](.github/workflows/ci.yml),
and [release guide](RELEASING.md) define the artifact and tag procedures.

The image tag follows GCC 16 release candidates and moves often. The daily
`m68k toolchain update` workflow compares the pin with the tag. When they
differ, it moves every pin (`tools/m68k-toolchain-pin.sh set`) on the
`build/m68k-toolchain` branch and opens or updates a pull request, on which CI
runs as usual. It acts as the ZZ9000 toolchain GitHub App (organization
variable `M68K_TOOLCHAIN_APP_ID`, secret `M68K_TOOLCHAIN_APP_PRIVATE_KEY`).
`tools/m68k-toolchain-pin.sh current` prints the pinned image.

`make package-local` creates `zz9000-drivers-local.lha` and needs an `lha`
with compression support. CI uses the `lha` in the compiler image. Release
binaries come from CI; the [binary policy](docs/BINARY_POLICY.md) describes
the source-tree exceptions.

### Testing pattern fills

Download the `zzpattern` artifact from a CI run or run `make zzpattern`
and copy `rtg/tests/build/zzpattern/` to the Amiga. The test needs a
68020 or later, AmigaOS 3.0 or later and Picasso96 or CyberGraphX.
It is not part of the installer.

Run `zzpattern` from a Shell in a writable directory. It draws 8, 128,
256 and 512-row patterns with `RectFill()` in JAM1, JAM2 and COMPLEMENT
modes, then compares the pixels with the pattern. On Zorro II, drivers
through 3.0.0-rc2 could leave the area blank for 256 and 512 rows.

`zzpattern WB` tests only the default public screen (normally Workbench,
12 cases). Without `WB` it also tries 640x480 screens at 8, 16 and
24/32 bits, for up to 48 cases.
Check the output for skipped screens. The program prints the results
and overwrites `zzpattern.txt` in the current directory. It returns 5
on errors or if no tests ran, otherwise 0.

## Provenance and license

This independent fork is maintained by Dimitris Panokostas for BlitterStudio
and has no affiliation with MNT Research GmbH. MNT Research designs and
manufactures the ZZ9000 hardware. Send hardware questions to MNT Research and
driver, installer, or fork issues to this repository's
[issue tracker](https://github.com/BlitterStudio/zz9000-drivers/issues).

The original source is at <https://source.mnt.re/amiga/zz9000-drivers>.
Dimitris Panokostas contributed RTG optimisation, scanline tools, ZZTop
settings work, USB, SD boot, firmware update and restore, network diagnostics,
SDK and AmiSSL packaging, CI, releases, and installer updates. Xanxi created
the V1 and V2 scanline bitstreams. Henryk Richter wrote the network-driver
base in 2018.

Thomas Suess contributed [zzpattern](https://github.com/BlitterStudio/zz9000-drivers/issues/323#issuecomment-8161511272)
under the [MIT licence](rtg/tests/zzpattern/LICENSE).

SPDX-License-Identifier: `GPL-3.0-or-later`. See
<https://spdx.org/licenses/GPL-3.0-or-later.html>.
