<!--
  Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
  SPDX-License-Identifier: GPL-3.0-or-later
-->

# ZZTop 3

ZZTop is the ZZ9000 Workbench control panel. It shows card health, changes
native-video output, scanlines and output gamma, calibrates the captured
Amiga picture, controls the ZZ9000AX mixer, edits `ZZ9000.CFG` on the microSD
card, and installs or restores firmware.

ZZTop runs on AmigaOS 3.0 or later and needs a detected, configured ZZ9000.
It uses the screen's font and lays its window out for it, with compact and
minimal forms for small screens: NTSC HighRes 640x200 with an 8-pixel font
such as topaz 8, and PAL HighRes 640x256 with fonts up to 13 pixels. The
window, with its title bar and borders, has to fit the height of the screen.
When it does not fit below the screen's title bar, it opens over the lower
part of that bar and ends on the last line of the screen. On a screen too
short for its font, ZZTop does not open and says how many lines are missing.

`asl.library` opens the file and drawer requesters. **Check online**
needs a running TCP/IP stack (`bsdsocket.library`) and AmiSSL 6.1 or later;
without AmiSSL 6 it is disabled and the rest of ZZTop works as usual.
The live mixer needs `zz9k.library` with audio support. You can edit the
HDMI audio setting without it.

## Starting ZZTop

Start `ZZTop` from Workbench. It has no command-line options or Workbench
ToolTypes.

Choose a page from the list at the left. The normal list contains Status,
Display, Audio, System, [Clocks](#clocks), Firmware, and Modules. Clocks sits
under System and Modules under Firmware. Firmware without module-status
support disables its Modules page. **Settings > Advanced controls** adds
Capture, Scenes and Diagnostics and unlocks the CPU overclock slider on
cards that support it. This choice is kept in
`ENV:ZZTopAdvanced`; it is a program setting, not a ToolType.

On small screens the page title moves into the window title. The footer
shows the last result or error beside **Revert** and **Save**. The menus
provide **Project > About**, **Project > Quit**, **Edit > Save**,
**Edit > Revert**, and **Settings > Advanced controls**, with the shortcuts
`?`, `Q`, `S`, `R`, and `A`. To share the card details with someone helping
you, choose [Project > Save report...](#diagnostics).

## Saving, reverting, and quitting

Changes have one of three effects.

| Effect | Settings |
|---|---|
| Live | Scanlines, output gamma, the CPU and RasterIX clocks and Zorro III writes where supported, live picture alignment and sampling, capture geometry where supported, and mixer controls |
| After a reboot | Fast RAM |
| After a power cycle | HDMI audio, native-output profile, capture adjustments that cannot apply live, interrupt, MAC address, SD-card boot image, RTG options, and the CPU overclock |

The title counts unsaved card settings and flags unsaved audio separately.
It shows `reboot` for Fast RAM or `power off/on` if the card must restart.
That reminder stays across pages and later saves until you close ZZTop or
save the original values again.

**Save** checks the MAC address, SD image name and capture settings first.
If a check fails, ZZTop opens the relevant page and shows the reason in the
footer. For a bad address or file name it puts the cursor in that field.
If the checks pass, ZZTop saves the mixer settings and restores any other
settings the firmware overwrote. It then rereads `ZZ9000.CFG` and writes
only your changes into the latest file.
The status line says reboot when only Fast RAM changed, and power-cycle
when any other boot-time setting changed.

**Revert** restores the saved live capture, scanline, gamma, CPU clock,
RasterIX clock, Zorro III write, and audio state, then reloads the settings
file. If a restore fails, ZZTop reports the failure and does not treat the
previous state as known.

When quitting with live or audio changes, select **Save**, **Keep unsaved**,
**Discard**, or **Cancel**. With card-file-only changes, the choices are
**Save**, **Discard**, and **Cancel**.

**Keep unsaved** leaves live changes running but loses file-only edits. An
Amiga warm reset does not restart the card, so unsaved CPU clock, RasterIX
clock and Zorro III write choices stay in effect until the card restarts, for
example at a power cycle.
Output gamma is different: an Amiga reset restores the curve the card loaded
when it started.

`ZZ9000.CFG` handling requires firmware 2.3 or later. ZZTop keeps fields it did
not change when it rewrites the file. Firmware keeps the previous card file as
`ZZ9000.BAK`; comments in a hand-written file are not retained. A write that
would exceed the firmware file limit is rejected.

## Status

Status is read-only. It reads the health values twice per second and updates
the display at the same rate. While the CPU clock policy is **Auto**, it
updates the display when you open the page and then every 6 seconds. On an RTG
screen each update is drawing work for the card, and Auto needs 5 seconds
without work to reach 400 MHz. It shows:

- card model and Zorro II or Zorro III bus;
- firmware version, its build id when available, and a reason why some
  controls may be missing. [Diagnostics](#diagnostics) lists each feature;
- FPGA temperature, its minimum and maximum since ZZTop started, `VCCINT`, and
  `VCCAUX`;
- ZZ9000AX/audio availability and native-video signal information;
- SD-card boot state and `ZZ9000.CFG` read status and size;
- in the **Clocks** row, where supported, the ARM CPU frequency and whether
  the RasterIX clock is awake or asleep. In **Auto** the first reading after
  you open the page usually shows the [working clock](#clocks) and later
  ones show the idle frequency. **(thermal)** after the frequency means the
  [temperature limit](#temperature-limit) is in effect. **CPU
  control lost** means the firmware can no longer change or report the CPU
  clock until the card restarts; and
- a notice for pending changes.

## Display

Display controls the native Amiga picture on HDMI. It offers only output and
refresh pairs supported by the installed firmware and bitstream. Changing an
output keeps the selected refresh when that pair exists; otherwise it selects
a supported refresh. The selected profile applies after a power cycle.

| Output | Refresh | `videocap_profile` |
|---|---|---|
| 1280x1024 - full detail | 60 Hz | `full_60` |
| 1280x1024 - full detail | Match Amiga | `full_exact` |
| 1920x1080 - centered | 60 Hz | `centered_1080p_60` |
| 1920x1080 - centered | 50 Hz | `centered_1080p_50` |
| 1920x1080 - centered | Match Amiga | `centered_1080p_match` |
| 800x600 / 720x480 - filtered | 60 Hz | `filtered_60` |
| 720x576 / 720x480 - filtered | 50 Hz PAL, 60 Hz NTSC | `filtered_pal` |
| 720x576 / 720x480 - filtered | PAL Amiga clock | `filtered_pal_exact` |
| 720x576 / 720x480 - filtered | NTSC Amiga clock | `filtered_ntsc_exact` |

Centered profiles are capability-gated. An unavailable centered profile is
stored as `full_60`. `Match Amiga` with the full-detail output uses fixed
approximations; `centered_1080p_match` follows the Amiga raster when the
firmware advertises that capability.

`ENV:ZZ9000-VCAP-800x600` and `ENV:ZZ9000-NS-VSYNC` override this selection.
When either is present, the page shows the output and refresh it selects.
**Copy value** and **Remove...** work as on the [System page](#system).

The page also provides these live controls:

| Control | Action |
|---|---|
| **Scanlines** | Choose `Off`, `Classic`, `Soft`, or `Gradient` on the left. On the right, choose `Darken odd lines` or `Darken even lines` for the selected style. |
| **Gamma** | Sets the output gamma `0.20`–`5.00` in `0.05` steps while you drag; the readout shows the value, or `Off` at `1.00`. Save writes `gamma = x.xx`, including an explicit `1.00` once you have moved it. The slider is disabled and reads `Not available` when the firmware or the loaded bitstream has no gamma LUT. |
| **Picture** | Reports the current framing and sampling state. |
| **Align picture...** | Opens a native PAL or NTSC Hires calibration screen. Arrow keys move one step, Shift plus an arrow moves 16 steps, Enter keeps the position, and Escape restores the position from before the screen opened. |
| **Find phase...** | Measures a C28 capture-engine test pattern, selects the middle of a clean range, and retests it. Keep the pattern screen in front. Enter keeps the result; Escape or Ctrl-C restores the previous phase. |
| **Reset picture** | Returns framing, sampling phase, and capture geometry to automatic settings. |

Live picture work needs firmware 2.8 or later with a matching bitstream.
Alignment also needs stable native frames and a capture path that matches the
staged output profile and sampling mode. Capture geometry needs firmware
acknowledgement. After changing between full-detail and filtered capture
paths, align the picture again after the power cycle.

## Capture

Capture is an advanced child page under Display. It is disabled when firmware
configuration support is unavailable, and individual controls are disabled
when their live-capture capability is unavailable.

| Control | Values and behaviour |
|---|---|
| **Sample mode** | `Average (recommended)`, `Even fields (diagnostic)`, or `Odd fields (diagnostic)`. The card applies this live when supported on the running capture path. Otherwise save it and switch the Amiga off and on. |
| **Sampling phase** | Fine and coarse controls for the active capture engine. The step buttons are `-28`, `-1`, `+1`, and `+28`. C28 accepts `-896..895`; E7M accepts `-255..255`. ZZTop saves a live value only after the card confirms it. |
| **Last phase sweep** | Result of the most recent phase search. `=` means every measured phase in the group was clean, `+` means mixed, `.` means dirty, and `|` marks the current phase. |
| **Crop H** and **Crop V** | Signed crop values with an **Automatic** control. |
| **Capture width** and **Capture height** | Width is `256..1280` in 16-pixel steps; height is `100..1024`. Each has an **Automatic** control. |
| **Picture actions** | **Align picture...**, **Find phase...**, and **Reset picture** are also available here. |

Typed values are committed before changing page and before Save, Revert, or a
quit decision. An Automatic crop, phase, width, or height clears its native
configuration key. Geometry requests show both the requested value and the
value acknowledged by the card.

## Audio

### HDMI audio

**HDMI audio** shows the setting for the next cold boot. **On** sends the
ZZ9000AX line-out mix to HDMI as well. Choose **Off** for DVI output or
**Default (off)** to remove the `hdmi_audio` line. Click **Save**, then
switch the Amiga off and on.

A stock ZZ9000AX installation lacks the digital connection to the HDMI
transmitter. ZZTop cannot detect that connection. Before choosing **On**,
check the [wiring, firmware, bitstream and display requirements](https://github.com/BlitterStudio/zz9000-firmware/blob/master/docs/configuration.md#hdmi-audio).

### Mixer

The live mixer requires the ZZ9000AX daughterboard,
`zz9k.library`, the firmware audio-control capability, and a responding
control-state request. The page identifies the missing condition. **Retry** is
available only for a transient audio-control-plane response failure.

- **Scene** selects one of eight scenes.
- **Paula level** and **AX level** set the two mix levels. Their `0..255`
  ranges are constrained by the card calibration and current mix boundary.
- **Set mix** sets Paula to three quarters of its ceiling and AX to twice
  the Paula value.
- **Mix limit** shows the weighted combined level against the limit.
- **Meters** show output left/right and input left/right peaks in `-60..0`
  dBFS, plus output clipping, underruns, limiter activity, input clipping, and
  overruns since the page opened. ZZTop reads the meters every 300 ms
  while Audio is visible and stops when you leave the page. `--` means a
  reading is unavailable. After three missed readings the affected meters
  show `--` until the card responds. `Limit hits: 0` means the limiter has
  not triggered during this measurement.

Save asks the firmware to persist the audio state. Meter values need the
separate audio-metering capability.

## Scenes

Scenes is an advanced child page under Audio. The controls above **All scenes**
edit the selected scene. Separation and the two calibration values below it
affect every scene.

| Group | Controls |
|---|---|
| Scene | **Scene** selector and **Name**, up to 16 characters |
| Master | **Output lowpass** (`1..23900` Hz), **Volume**, **Pre-gain**, and **Pan** (`0..100`, where `50` is centre) |
| Separation | **Separation** (`0..100` percent) for all card output, Paula and AX alike: `100` is full stereo, `0` is mono, and about `70` suits headphones. It is not part of a scene and Save keeps it as `audio_separation`. The slider is disabled when the firmware does not report stereo separation in its audio control state |
| Equaliser (Hz) | Ten bands: `31`, `63`, `125`, `250`, `500`, `1k`, `2k`, `4k`, `8k`, and `16k`; the middle position is flat |
| Card calibration | **Paula clean ceiling** and **AX clean ceiling**, each `1..4095` |

Volume, pre-gain, pan, separation, and equaliser controls update while being
dragged. Output lowpass is applied after release. Changing either calibration
value blocks other audio edits until the card acknowledges the paired
calibration.

## System

Zorro III writes apply at once. Fast RAM applies after a reboot, and the other
System settings apply after a power cycle. The page is disabled when firmware
configuration support is unavailable. For CPU and RasterIX settings, select
[Clocks](#clocks) below System.

| Group | Controls and settings |
|---|---|
| Interrupt | **INT6 (default)** or **INT2**. Use INT2 only when an INT6 conflict prevents ZZ9000 devices from working. Set J4 to the selected interrupt; a mismatch can lock the machine when a network cable is connected. |
| Zorro III writes | **Fast** (the default), **Safe** or **Fastest**; see [Zorro III writes](#zorro-iii-writes). The control shares a row with **Interrupt** and appears only on a Zorro III card whose firmware and bitstream have the setting; on other cards ZZTop keeps an existing line unchanged. |
| Network | **Use the card's built-in address** or enter a MAC address as `aa:bb:cc:dd:ee:ff` (hyphens are also accepted). |
| SD card boot | **Boot from an SD card image** and an image filename in the microSD root. An empty setting leaves the firmware default, `zz9000.hdf`; disabled boot writes `hdf = off`. |
| Graphics | **Off-screen bitmaps in card memory (for incompatible software)** and **Video overlay window (needed by in-window ZZPlay)**. Both default to on. |
| Memory | **Zorro III Fast RAM**, with a status that shows On, Off, a pending reboot, or a fail-closed boot result. |

`ENV:ZZ9K_INT2` and a valid `ENV:ZZ9K_MAC` override their card-file values.
Only active overrides have buttons. **Copy value** copies the override into
the editor. Choose **Save** to write it to the card. The override still takes
priority. **Remove...** asks before deleting both the `ENV:` and `ENVARC:`
copies immediately. **Revert** cannot bring them back.

### Zorro III writes

This setting selects how early the card answers the Amiga on the Zorro III
bus.

| Choice | What the card does |
|---|---|
| **Safe** | Uses the write timing of earlier firmware. |
| **Fast** (the default) | Answers a write to card memory as soon as it hands the data to its memory, one bus step earlier. |
| **Fastest** | As Fast, and also answers a write before the Amiga's data strobes and reads card memory a line ahead. |

Measured with BusSpeedTest on an A4000 with a 68060 at 50 MHz, in millions of
bytes per second:

| Longword access | Safe | Fast | Fastest |
|---|---|---|---|
| Writes | 9.9 | 11.0 | 14.1 |
| Reads | 6.3 | 6.3 | 8.3 |

Choose a slower level if the picture or file transfers show errors. A choice
applies at once, so switch to the slower level first and then click **Save** to
keep it across cold boots.

The control shows the level the card reports, also when another program changes
it. ZZTop notices such a change within about a second on any page, and again
before it saves. A bitstream that cannot run Fastest selects Fast instead, and
firmware that does not know Fastest keeps the level it was on. Without a
`zorro3_write` line
the firmware uses Fast, and it stays on Safe when it cannot read the file or the
line. When the card is on another level than the file asks for, ZZTop counts
that as an unsaved change, so **Save** writes the level shown and **Discard**
leaves the file as it is.

Fast RAM is fail-closed. The firmware leaves it disabled after a malformed,
truncated, missing, unreadable, slow, or failed configuration read. A saved
Fast RAM change takes effect at the next reboot.

## Clocks

Select **Clocks** under **System**. The CPU and RasterIX policies apply
immediately. Click **Save** to keep them across cold boots. If a control
says **Unavailable**, ZZTop preserves its setting in `ZZ9000.CFG`.

**CPU clock** sets the ARM CPU policy:

- **Auto** (the default) uses the working clock, normally 667 MHz, while
  busy. It drops to 500 MHz after 500 ms without work and to 400 MHz after
  5 seconds if the card supports that speed. Drawing, SDK requests, bursts
  of network traffic and audio in use count as work.
- **Performance** keeps the CPU at the working clock.
- **Power saving** keeps it at 500 MHz even under load.

The [temperature limit](#temperature-limit) can hold **Auto** and
**Performance** below the working clock.

**RasterIX clock** controls the 3D renderer on Zorro III cards with clock
gating. **Auto** stops the clock when idle. **Always on** keeps it running.

**Running at** shows the CPU speed alongside a temperature readout.
In Auto, the display updates every 6 seconds so the redraws allow deep idle.
If the PLL fails to lock, the CPU stays at 500 MHz and clock control is
unavailable until the card restarts.

### Temperature limit

Firmware with a CPU temperature limit lowers the CPU clock while the card is
hot. **Running at** then shows the current speed and **thermal limit**:

| Running at | Meaning |
|---|---|
| `900 MHz (thermal limit)` | The CPU runs at the limit. |
| `400 MHz, idle, thermal limit 900` | **Auto** is below the limit for lack of work. |
| `1000 MHz, thermal limit 900` | The clock has not reached the limit's speed yet. |

The limit does not change your clock policy, the overclock setting or
`ZZ9000.CFG`. The temperatures and speeds are listed under
[ARM CPU temperature limit](https://github.com/BlitterStudio/zz9000-firmware/blob/master/docs/configuration.md#arm-cpu-temperature-limit)
in the firmware manual. Firmware without this limit reports none, and ZZTop
shows the speed alone.

**Sensor fault** means the card returned a reading outside the sensor
range. ZZTop excludes it from the temperature range. Check the cooling
and sensor before running the card above its rated speed.

### CPU overclock

Enable **Settings > Advanced controls** to change the working clock.
The **Overclock** slider runs from 667 to 1100 MHz in steps of 16.67 MHz.
Click **Save**, then power-cycle the Amiga. Returning the slider to 667 MHz
removes `cpu_overclock` from `ZZ9000.CFG`. On older firmware the slider
stays disabled and **Save** keeps any existing line.

The Zynq-7020 is rated for 667 MHz (speed grade -1) or 766 MHz (-2).
Higher clocks exceed the chip's rating. After a watchdog reset the firmware
skips the overclock for one boot. A saved report lists the working clock
when the card has an overclock plan.

## Firmware

The Firmware page shows the running firmware version and update-protocol
status. Firmware that reports its patch level shows three numbers, such as
`2.8.1`; older firmware shows `2.8`. When the firmware reports a build id, the
12 hex digits of the source revision it was built from, the id follows the
version. For a known release candidate both **Status** and **Running** show
the RC number, for example `3.0.0-rc2, build 3712cca5d9d7`. This is the
image running on the card. Installing another image does not change it until
the card restarts. A warm Amiga reset leaves the card running.

After an online firmware install, **Next start** shows the version ZZTop
wrote to the card. It replaces the update support line for this session.
Installing a local file or restoring a backup clears the version because
ZZTop does not know which release that image contains.

ZZTop recognises candidates by their exact build id, starting with 3.0.0-rc2.
RC1 did not report an id. For a newer RC downloaded by ZZTop, it remembers
the tag under `ENVARC:ZZTopRC-<build id>` after verifying the bundle. This
lets ZZTop identify that RC even before you update the drivers. An unknown
build shows no RC number. ` (modified)` means the firmware was built with
local changes.

The support line reads `Firmware accepts and verifies updates.` when the
firmware checks transfer CRCs, and `Firmware accepts updates; no CRC check.`
when it does not. A verified install resends a damaged chunk and, when a
file still fails its check, reports `data damaged on the way to the card`
with nothing installed. The checks and limits are described under
[ZZFwUpdate transfer verification](../docs/cli-tools.md#transfer-verification).

### Updating online

1. Check that **Board** names the right firmware build. ZZTop selects the
   build the card is running when the firmware identifies it (2.8 or later);
   otherwise it selects the plain Zorro II or Zorro III build. The A500 and
   A500+ builds are interchangeable.
2. Tick **Include Release Candidates** to check for test releases as well as
   stable releases. The box is off by default. ZZTop remembers your choice
   in `ENVARC:ZZTopIncludeRC`.
3. Select **Check online**. **Latest** shows the GitHub release tag.
   For the same version, RC3 follows RC2 and the final release follows all
   candidates. Changing **Board** or **Include Release Candidates** clears
   the result.
4. Select **Download and install...**. Choose **Both** for firmware and drivers,
   **Firmware only** to keep your current drivers, or **Drivers only** if you
   already updated the card. Only the drivers are offered if the card cannot
   update from AmigaOS or the release has no image for the selected board.
5. For drivers, choose where to unpack the package. Allow space for both the
   archive and its contents (about 26 MB for 3.0.0-rc3). ZZTop starts the
   normal [Installer](../installer/README.md) so you can choose components.
   After installing drivers, reboot the Amiga.
6. If you also updated firmware, follow
   [Restarting after a firmware update](#restarting-after-a-firmware-update)
   instead of a normal reboot. If the previous firmware could not install
   modules, repeat **Firmware only** after restarting.

ZZTop uses `C:zz9k-archive` from the [SDK tools](../sdk/README.md) to
unpack drivers. It uses the ZZ9000's LHA decoder when available and the
Amiga CPU for files the card cannot decode. If you skipped the SDK tools,
ZZTop can use `C:LhA` instead. You need only one of these commands, plus
AmigaOS Installer in `SYS:System`, `C:` or `SYS:Utilities`.

ZZTop downloads the drivers with the exact firmware release
tag, including the candidate number. It checks the archive's size and
SHA-256 against GitHub before unpacking it in a new `ZZTop-<tag>-<number>`
drawer. It removes the archive but keeps the unpacked files. To run Installer
again, open `zz9000-drivers-<tag>/ZZ9000Installer/Install ZZ9000` inside
that drawer. Delete the drawer when you no longer need it.

With **Both**, ZZTop prepares both packages before writing to the card.
Escape or the close gadget cancels a download. If a download or extraction
fails, ZZTop does not flash the card. If the firmware install fails, ZZTop
does not start Installer. Once Installer opens, cancelling it will not undo
the firmware update. ZZTop waits for Installer to close before offering a
restart.

For firmware, ZZTop extracts `BOOT.bin` and direct `ZZ9K/*.ZZM` entries
into a temporary drawer in `T:` and verifies `BOOT.bin` plus each module
header and image SHA-256. It uploads modules first and `BOOT.bin` last,
then removes the temporary drawer.

ZZTop looks for AmiSSL when the Firmware page is first shown. It opens
`amisslmaster.library` version 6, which AmiSSL 6.1 and later provide and
AmiSSL 5 does not, and closes it again. If it is missing, **Check online** is
disabled and **Latest** reads `Needs AmiSSL 6.1 or later`. **Download and
install...** stays disabled until a successful check. Choosing a file
and restoring the previous firmware do not use AmiSSL. A missing TCP/IP stack
is not detected in advance, because one can start after ZZTop; **Check
online** then fails with `No TCP/IP stack is running`.

**Latest** shows the release tag and one of these results:

| Result | Meaning |
|---|---|
| `update available` | The release is newer than the running firmware. |
| `running` | The card runs the latest release. |
| `may be newer` | The card cannot report its patch level and the release is a patch release of the same `major.minor`. |
| `older than running` | The card runs a newer version, for example an RC of the next release when checking stable releases only. |
| `running RC unknown` | The version numbers match the RC, but ZZTop does not recognise the running build id. It cannot tell which is newer. |
| `pre-release build running` | The latest release is 3.0.0 or later and has the installed version number, but the card reports no build id. The card runs a pre-release build of that version, and **Download and install...** installs the release. |

An RC needs the matching drivers. ZZTop skips other kinds of pre-release.
The archive's `ZZ9000.CFG` is not installed;
the card keeps its own settings file. ZZTop refuses an image for the other
Zorro bus and asks again before installing a build other than the running
one. Firmware older than 2.8 cannot report its build, so ZZTop then asks
before installing anything other than the plain Zorro II or Zorro III build.
A build for the wrong machine may not start, and recovery then needs the
microSD card in another computer.

The firmware download needs up to 4 MB free in `T:`. GitHub limits anonymous release
queries to 60 per hour from one address; ZZTop reports when the limit is hit.
On older cards that cannot report a patch level, **Latest** can still say
`may be newer` after an update. The version installed on the SD card does
not tell ZZTop which patch is running.

### Installing a file

1. Select **Choose file...** and select a release `BOOT.bin`.
2. ZZTop finds valid modules in its sibling `ZZ9K/` drawer and lists the
   files that will be installed. Select **Install file...**, confirm the request, and
   wait for the complete transfer. Modules are installed first, then ZZTop
   promotes the image to `BOOT.bin` and saves the previous image as
   `BOOT.bak`. `ZZ9000.CFG` is never installed.
3. Follow [Restarting after a firmware update](#restarting-after-a-firmware-update).

### Restoring the previous firmware

**Restore previous firmware** promotes `BOOT.bak` to `BOOT.bin`. This discards
the current `BOOT.bin` and leaves no backup. Drivers and modules stay as
they are. Restore works only while the card can
boot and communicate with ZZTop; restore an unbootable card's microSD card on
another computer. Transfers and restore are disabled until the updater probe
succeeds, and during a transfer.

### Restarting after a firmware update

After ZZTop installs `BOOT.bin` or restores `BOOT.bak`, the card still runs
the previous image. If that running firmware supports software restart and
the Amiga has no ZZ9000 Fast RAM configured, ZZTop offers **Restart now**.
Save your work, close other applications and wait for disk activity to stop
before choosing it. ZZTop closes its window and restarts the card, then
cold-reboots the Amiga. The display may go blank while the card restarts.

Choose **Later** to keep working, and switch the Amiga off and on when ready.
If ZZTop does not offer a restart, including when the running firmware is too
old or the card supplies Fast RAM, switch the Amiga off and on to load the new
image.

## Modules

Modules is an indented child page under Firmware. It lists each optional
module's name, version and state. A rejected module shows the reason:
ABI, hash, slot or service. ZZTop selects the first problem it finds. Select any
module to see what to do about its state. **Refresh** rereads the firmware
manifest. Changes to `ZZ9K/` take
effect after a reboot. The page disables **Refresh** when the firmware does
not advertise module-status support.

## Diagnostics

Diagnostics is an advanced page for observation and safe checks.

- **Board** shows the Zorro revision, board address, FPGA temperature, and its
  session range.
- **Raw registers** lists hardware and firmware versions, capability bits,
  temperature, `VCCAUX`, `VCCINT`, USB, SD-card and SD-boot states, scanline
  mode and parity, video-capture statistics, audio configuration, and updater
  status.
- **Card features** appears above the raw registers. It lists video, gamma,
  clock, Zorro III, module and audio support. `Not reported by card` means
  the card did not advertise the feature. `Zorro II bus` identifies options
  that require Zorro III. Without `zz9k.library`, audio capabilities are unknown.
- **Run bus probe** reads the identity register eight times and reports the
  result.
- **Reset range** starts a new temperature range.
- **Audio debug log** enables or disables logging to `T:zztop-audio.log`.

Dynamic register and temperature values refresh twice per second.

**Project > Save report...** works with or without Advanced controls.
Choose a file for a plain-text copy of the ZZTop version, running firmware
and build, a CPU overclock in use, bus, Advanced controls setting, card
features and module states.
The report leaves out the MAC address and local paths. ZZTop does not send
it anywhere. Copy the file to disk before rebooting if you save it in `RAM:`.
If you replace a file, ZZTop writes the new report in the same drawer
before moving the old file. Allow enough space for both.

## Settings file fields

ZZTop reads and writes the following settings. Values marked
Automatic are omitted or commented out when saved.

| Field | Values |
|---|---|
| `videocap_profile` | `full_60`, `full_exact`, `filtered_60`, `filtered_pal`, `filtered_pal_exact`, `filtered_ntsc_exact`, `centered_1080p_60`, `centered_1080p_50`, `centered_1080p_match` |
| Legacy native-video fields | `videocap_mode = pal|800x600`, `videocap_shres = full|filter`, `nonstandard_vsync = off|pal|ntsc` |
| `videocap_sample` | `average`, `even`, `odd` |
| `videocap_crop_h`, `videocap_crop_v` | `0..4095`, or Automatic |
| `videocap_phase` | `-255..255`, or Automatic |
| `videocap_c28_phase` | `-896..895`, or Automatic |
| `videocap_width` | `256..1280`, in 16-pixel steps, or Automatic |
| `videocap_height` | `100..1024`, or Automatic |
| `scanline_mode` | `0..3` |
| `scanline_parity` | `0` or `1` |
| `gamma` | `0.20..5.00`; set live on the Display page or with `ZZGamma` |
| `int2`, `offscreen_bitmaps`, `video_overlay`, `fast_ram` | `on` or `off` |
| `hdmi_audio` | `on` or `off` (default). ZZTop also reads `1` and `0`. |
| `rasterix_clock` | `auto` (default) or `on` (always on) |
| `cpu_clock` | `auto` (default), `performance` or `powersave` |
| `cpu_overclock` | `667..1100` MHz in steps of 16.67 MHz; `667` or no line is the default clock |
| `zorro3_write` | `fast` (default), `safe` or `fastest` |
| `mac` | Six hexadecimal octets separated by `:` or `-` |
| `hdf` | Image filename in the microSD root, or `off` |

The firmware audio save owns `audio_active`, `audio_baseline`,
`audio_separation`, `audio_limiter`, `audio_ceiling_paula`,
`audio_ceiling_ax`, and the eight scene groups
`audio_scene<N>_{lpf,eq01,eq23,eq45,eq67,eq89,out,pan,nm1..nm8}` for
zero-based `N=0..7`. ZZTop keeps these fields unchanged while it completes a
shared Save.
