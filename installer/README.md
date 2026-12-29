<!--
  Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
  SPDX-License-Identifier: GPL-3.0-or-later
-->

# ZZ9000 AmigaOS Installer

The `ZZ9000Installer` drawer in a driver release installs the ZZ9000 drivers,
tools, manuals, and optional SDK and AmiSSL payloads on AmigaOS. Unpack the
release LHA and double-click `Install ZZ9000`. The script puts each file in
its AmigaOS destination, keeps backups of the files it replaces where listed
below, and asks the questions described below.

## Install a release

ZZTop 3.4 and later can [download the matching package and start Installer](../ZZTop/README.md#updating-online).
If you start that way, skip to step 3. Install the SDK commands to let
ZZTop use `zz9k-archive` for future updates without a separate copy of LhA.

1. Unpack the release LHA on the Amiga and open `ZZ9000Installer`.
2. Double-click `Install ZZ9000`.
3. For Picasso96 RTG support, install Picasso96 first and select either the
   `Altais` or `ZZ9000` monitor. When `Libs:Picasso96/rtg.library` is version
   40 or newer, the script asks whether to install the Picasso96 driver and
   settings. Without `rtg.library` it skips that part and installs the rest.
   Answer No, or let it skip, when another RTG system, such as PrismRTG,
   supplies its own ZZ9000 driver.
4. Choose the Zorro II-safe profile unless the machine has a Zorro III
   ZZ9000. The Zorro III profile enables the 1920x1080x32 screen mode. At the
   Novice user level the script does not ask and installs the Zorro II-safe
   profile. The exception is a `Devs:Picasso96Settings` that this installer
   placed before (recorded in `ENVARC:ZZ9000.P96Settings`): Novice keeps that
   file. Run as Intermediate or Expert user to switch profiles.
5. Answer the optional USB, SDK, AmiSSL, ZZCapture, and command-path questions
   as needed.

The installer puts `ZZTop`, `ZZPlay` and `ZZView` in `SYS:Utilities/ZZ9000`
and the AmigaGuide manuals in `SYS:Utilities/ZZ9000/Docs`. At the Expert
user level, choose a different parent drawer to change both locations.
On an upgrade, choose the same parent as before so the installer can find
the old manuals.

## What the script installs

| Component | Source in `ZZ9000Installer/` | Destination and behaviour |
| --- | --- | --- |
| Picasso96 driver | `Libs/Picasso96/ZZ9000.card` | Optional; offered only when `rtg.library` 40 or newer is present. Offers to install or replace `Libs:Picasso96/ZZ9000.card`. |
| Monitor and P96 settings | Existing `Devs:Monitors/Altais`; `Devs/Picasso96Settings` or `Devs/Picasso96Settings-Z3` | Installed with the Picasso96 driver. Creates `Devs:Monitors/ZZ9000` from `Altais` when needed, removes the old `Altais` file after confirmation, sets `BOARDTYPE=ZZ9000`, `FAKENATIVEMODES=No`, and `DISPLAYCHAIN=Yes`, then installs the selected profile as `Devs:Picasso96Settings`. With neither monitor file present, it installs the card and settings and asks you to add the `Altais` monitor through the Picasso96 installer, then run this script again. |
| Poseidon USB | `Devs/USBHardware/zzusbhw.device` | Optional. Installs to `Devs:USBHardware/`; if that drawer is absent, offers to create it. |
| Network | `Devs/Networks/ZZ9000Net.device`; `Devs/NetInterfaces/ZZ9000Net` | Saves the entered MAC address in `ENVARC:ZZ9K_MAC` and installs the SANA-II driver in `Devs:Networks/`. Offers a [DHCP template for Roadshow and AmiNetXDuo](#network-and-audio). |
| AHI and MHI audio | `Devs/AHI/zz9000ax.audio`; `Devs/AudioModes/ZZ9000AX`; `Libs/MHI/mhizz9000.library` | Installs the AHI subdriver in `Devs:AHI/`, its AudioMode in `Devs:AudioModes/`, and the MHI library in `LIBS:MHI/`. The AudioMode lists three hardware mixing modes, which need the matched firmware and the `LIBS:zz9k.library` from the SDK runtime row; see [AHI hardware mixing](../ahi/README.md#hardware-mixing-modes). |
| SDK runtime | `Libs/zz9k.library`; `Libs/mpega.library`; `Classes/DataTypes/zz9k-picture.datatype`; `Classes/DataTypes/zz9k-sound.datatype`; `Storage/DataTypes/`; `Tools/zz9k-#?`; `Tools/ZZPlay#?`; `Tools/ZZView` and its icon; `Docs/zz9k-blockstore.guide` | Offered only when `zz9k.library` is in the release drawer. Installs `zz9k.library` and optional `mpega.library` in `LIBS:`, the picture and sound datatype classes in `SYS:Classes/DataTypes/`, the JPEG, PNG, WebP, MP3, FLAC, and Ogg Vorbis descriptors switched off in `SYS:Storage/DataTypes/`, the `zz9k-*` commands in `C:`, `zz9k-blockstore.guide` in the manuals drawer, and `ZZPlay` and `ZZView` in the program drawer. `ZZView` replaces `zz9k-view`: after copying it, the script deletes the old `C:zz9k-view`. Before it replaces a software `mpega.library` (one without "ZZ9000 SDK" in its version string), it copies that file to `LIBS:mpega-software.library`, unless that file already exists. The ZZ9000 `mpega.library` decodes through the saved library when the card cannot. |
| Accelerated AmiSSL | `Libs/AmiSSL/68020-40/amissl_v362.library`; `Libs/AmiSSL/68060/amissl_v362.library`; `Libs/AmiSSL/68020-40/amissl_v41x.library`; `Libs/AmiSSL/68060/amissl_v41x.library` | Offered only when the release drawer has a build and `LIBS:AmiSSL/amissl_v362.library` (AmiSSL 5.27) or `LIBS:AmiSSL/amissl_v41x.library` (AmiSSL 6) already exists. Replaces only the installed libraries: backs up each one once, then installs the chosen CPU build in `LIBS:AmiSSL/`. |
| Control panel | `Tools/ZZTop` | Installs in the program drawer. |
| Command-line tools | `Tools/ZZScanlines`; `Tools/ZZGamma`; `Tools/ZZFwUpdate`; `Tools/ZZNetStats`; `Tools/ZZDiag`; `Tools/ZZNetReady` | Installs each command in `C:`. |
| Native capture diagnostic | `Tools/ZZCapture` | Optional. Installs in `C:` when selected. |
| Trusted app launcher | `Libs/aar.library`; `Tools/aar-run`; `Tools/aar-run.info`; `Docs/aar-run.guide` | Launches trusted ARM apps. Installs `aar.library` in `LIBS:` first and asks before replacing an existing copy. It then installs `aar-run` and its icon in `C:`. The firmware SDK package supplies all four files. See the [SDK manual](../sdk/README.md#app-runtime) for app-runtime requirements and `aar-run.guide` for launcher behaviour. |

When a program goes into the program drawer, the last question offers, with Yes as
the default, to add the program drawer to `S:User-Startup`. It writes a
replaceable `;BEGIN ZZ9000` / `;END ZZ9000` block containing
`Path <drawer> ADD`, so Shells opened after the next reboot find those
programs by name.

## Manuals

Open `Docs` in the `ZZ9000` drawer to find the manuals for the components
you installed. `Docs` uses the system's default drawer icon. Double-click
a manual to read it in MultiView.

| Manual | Installed with |
| --- | --- |
| `ZZ9000Installer.guide` | Always |
| `usb-poseidon.guide` | `zzusbhw.device` |
| `ahi.guide` | AHI and MHI audio drivers |
| `sdk.guide` | SDK runtime |
| `zz9k-blockstore.guide` | SDK runtime |
| `amissl.guide` | Accelerated AmiSSL |
| `tools.guide` | Command-line tools |
| `aar-run.guide` | Trusted app launcher |
| `ZZCapture.guide` | `ZZCapture` |
| `ZZPlay.guide` | `ZZPlay` |
| `ZZTop.guide` | `ZZTop` |

### Firmware bundles

The installer does not write firmware to the card. After installation, use
`ZZTop` or `ZZFwUpdate` with an unpacked matching firmware release. They
install the release's `ZZ9K/*.ZZM` modules before `BOOT.bin` and leave the
card's `ZZ9000.CFG` unchanged. On firmware without the `ZZ9K/` updater
capability, install `BOOT.bin`, restart the card, then run the same release
install again to add the optional modules. The [ZZTop firmware
guide](../ZZTop/README.md#firmware) explains when ZZTop can restart the card
without a power cycle.

## Configuration, upgrades, and troubleshooting

### Picasso96

`ZZ9000.card` 2.4 and later uses the `BT_MNT_ZZ9000` board type. The first
time the script replaces an existing `Devs:Picasso96Settings` that it did not
place, it creates `Devs:Picasso96Settings.pre-ZZ9000-2.4` and, if absent,
`Devs:Picasso96Settings.bak`. It records the installation in
`ENVARC:ZZ9000.P96Settings`, so later runs skip those backups. Keep a separate
copy of custom settings before selecting either supplied profile.

`Picasso96Settings` is the shared Zorro II and Zorro III profile.
`Picasso96Settings-Z3` is for Zorro III only. Both contain the monitor DPMS
Standby, Suspend, and Active Off capabilities used by `ZZ9000.card`. The stock
templates use a 148571429 Hz pixel clock for 1920x1080. See the
[output and refresh profiles](../README.md#scandoubler-output-and-refresh) for
firmware and card requirements.

On Zorro III, accelerated rectangle fills, inversions and copies take fewer
bus writes. On both buses, text and icon drawing sends only the part of the
source bitmap it needs. This works automatically, even with hardware VBlank
off.

Native chipset video normally starts with `filtered_60`: 800x600 for PAL input
and 720x480 for NTSC input, both at nominal 60 Hz. On ZZTop's **Display**
page, select **Output** and **Refresh**, then save the setting. Enable
**Settings → Advanced controls** to reach the **Capture** page. When ZZTop
manages native output, remove any `ENVARC:ZZ9000-VCAP-800x600`,
`ENVARC:ZZ9000-NS-VSYNC`, and `ENVARC:ZZ9000-NS-VSYNC-NTSC` overrides.

### Picasso96 monitor ToolTypes

With Picasso96 3.7 and P96Prefs 47.22 or newer, expand the ZZ9000 board
to see the options in `ZZ9000.card` 2.17 or newer. Select a row to see
its description under **Adjust Item**. On older versions, open Information on
`Devs:Monitors/ZZ9000` in Workbench and edit the ToolTypes there.
Save and reboot to apply changes.

Leave an option unset to keep the driver's usual settings, including any
`ENV:` or `ZZ9000.CFG` settings. The installer adds no new overrides.

When you install the driver over an existing monitor, the installer runs
`Tools/ZZMigrateIcon` to shorten three active ToolTypes for P96Prefs:

| Old name | New name |
| --- | --- |
| `OFFSCREENBITMAPS` | `OFFSCREEN` |
| `ZZ9000-NS-VSYNC-NTSC` | `ZZ9000-NS-NTSC` |
| `ZZ9000-VCAP-800x600` | `ZZ9000-800x600` |

The installer keeps the value, writing `YES` for a bare flag. If both
names are active, it keeps the short one and removes the old one.
Disabled entries in parentheses and `ENV:` names stay unchanged.
If you copy the driver by hand, it reads both names with the same
precedence. Rename old entries in Workbench before editing them in
P96Prefs, which lists only the short names.

| ToolType | What it controls |
| --- | --- |
| `ASYNCBLIT` | [Drawing behind the CPU](#picasso96-drawing-behind-the-cpu) on Zorro III. |
| `OFFSCREEN` | Off-screen bitmaps in card memory on Zorro III. |
| `VIDEOPIP` | Picture in picture. On Zorro III this needs off-screen bitmaps. |
| `ZZ9000-BEAMSYNC` | [Scroll timing](#picasso96-scrolling) on Zorro III. Off by default. |
| `ZZ9000-VBLANK` | [Hardware VBlank](#picasso96-hardware-vblank). Off by default. Check jumper J4 before enabling it. |
| `VCAP` | Native video mode. Choose `720x576`, `CENTERED_1080P_60`, `CENTERED_1080P_50` or `CENTERED_1080P_MATCH`. |
| `NSVSYNC` | Native video sync: `NO`, `PAL` or `NTSC`. |
| `ZZ9000-800x600` | Legacy choice of `800x600` (yes) or `720x576` (no). `VCAP` takes precedence. |
| `ZZ9000-NS-VSYNC` | Legacy PAL sync. |
| `ZZ9000-NS-NTSC` | Legacy NTSC sync. Takes precedence over the PAL switch. `NSVSYNC` overrides both. |

P96Prefs allows four choices for `VCAP`. When you save, it can remove
a value that isn't on the list, even if you changed another option.
If your icon uses `VCAP=800x600`, set `VCAP` to **Use default** and
`ZZ9000-800x600` to **On** before saving. For other hand-entered
`VCAP` or `NSVSYNC` values, select the matching option first.

For a centered `VCAP` mode, remove all three sync ToolTypes. Even an
explicit `NO` switches the driver out of centered mode.

### Picasso96 drawing behind the CPU

On Zorro III, the card can answer a fill, copy, inversion or line before it has
drawn it, so the CPU prepares the next one while the card draws. In P96Speed at
640x480 in 256 colours on an A4000 with a 68060 at 50 MHz, RectFill went from
13504 to 21097 operations per second, BltBitMap from 13165 to 14907 and
ScrollRaster X from 1468 to 1567.

The driver turns on the queue when the firmware reports register `0x144`.
If the card also supports batching at `0x148`, the driver can send eight
drawing commands with one register write. The card picks up even a single
command without waiting for the batch to fill. Applications need no changes.

With queue support alone the driver sends one command per register write.
With neither feature it waits for each draw. Zorro II is unchanged.

Before Picasso96 lets the CPU read or write a bitmap, the driver waits
for outstanding draws. Always lock the bitmap before accessing its pixels.
Otherwise a late fill can overwrite what the CPU just wrote.

To turn off both features, add `ASYNCBLIT=NO` to the ToolTypes of `Devs:Monitors/ZZ9000`,
or create `ENVARC:ZZ9000-NO-ASYNCBLIT`, and reboot. `ASYNCBLIT=YES` in the
ToolTypes wins over the variable.

### Picasso96 scrolling

To reduce tearing on Zorro III, add `ZZ9000-BEAMSYNC=YES` to the ToolTypes
of `Devs:Monitors/ZZ9000` and reboot. Remove it and reboot to turn it off.
You don't need hardware VBlank interrupts or a jumper change.

The driver can wait for the display to scan past the area about to
scroll. Upward and sideways scrolls copy from top to bottom and can
start behind the scan, before it leaves the area. Downward scrolls
wait for the whole area.

For waits of 1.1 ms or more the driver lets other tasks run when
possible and asks to wake up 0.65 ms early. It checks the Amiga's
E-clock for the rest of the wait, then reads the card again. If the
timer is unavailable, it polls the card instead. This option is off
by default.

The driver copies immediately if it expects to wait more than 4 ms or
the copy would take too long. You may still see tearing in those cases.
If another task is busy, the drawing task can wake up late and miss
the intended frame. The 4 ms limit applies to the planned wait.

This requires firmware that reports the time to the next HDMI blank.
Only overlapping copies of 64 KiB or more on the visible screen qualify.
Off-screen copies, panned or split screens and modes with nonstandard
timings are unaffected.

When the driver recognizes the faster overlapping copies introduced in
[firmware #511](https://github.com/BlitterStudio/zz9000-firmware/pull/511),
it can start some scrolls sooner and synchronize taller ones. It uses
the original timing for older or unrecognized firmware and for copies
narrower than 256 bytes per row.

### Picasso96 hardware VBlank

The ZZ9000 can wake a waiting Picasso96 task when the HDMI display reaches
vertical blank, the interval between frames. The CPU can run other tasks
instead of polling the card. This can help a program time a buffer switch.
It does not speed up the blitter or prevent tearing when Workbench draws
directly into the visible bitmap.

Software timing is the default. To enable hardware interrupts:

1. Back up `Devs:Monitors/ZZ9000.info` outside `Devs:Monitors` before
   editing the icon. Keep the backup on disk so it survives a reboot.
2. Check that the interrupt setting matches jumper J4. A mismatch can
   freeze the Amiga. The default is INT6. For INT2, set `int2 = on` in
   `ZZ9000.CFG` or create `ENVARC:ZZ9K_INT2`. The driver selects INT2
   whenever `ENV:ZZ9K_INT2` exists, even if it contains `0`. For INT6,
   remove any saved INT2 override and turn off INT2 in the card file.
3. In Workbench, select `Devs:Monitors/ZZ9000`, open Information, add
   `ZZ9000-VBLANK=YES` to the ToolTypes and save. Reboot the Amiga. If
   you changed `ZZ9000.CFG`, power the machine off and on so the card
   reads the new setting.

To return to software timing, remove the ToolType and reboot. If Workbench
does not start, choose **Boot With No Startup-Sequence** in the Early
Startup Control menu, restore the saved icon to
`SYS:Devs/Monitors/ZZ9000.info` and reboot.

`WaitTOF()` and `WaitBOVP()` can both return immediately during the current
blank. A program that needs a new frame on each call must let that blank
end before waiting for the next one. Otherwise two calls can return in
the same frame.

The driver releases the interrupt when switching to native video so
WHDLoad.Audio can use it. Picasso96 can request one retrace before it
switches back to RTG.

### Poseidon USB

Install Poseidon before selecting `zzusbhw.device`. If Poseidon does not bind
the device after installation, open Trident's Hardware page, add
`zzusbhw.device` with unit `0`, save, then reboot or restart Poseidon.
`usb-poseidon.guide` covers setup and fault diagnosis.

### Network and audio

The installer saves the MAC address you enter in `ENVARC:ZZ9K_MAC`. To change
it later, edit that file. Firmware 2.3 and later can also read `mac` from
`ZZ9000.CFG`; the ENV value takes precedence.

For Roadshow or AmiNetXDuo, the installer offers a DHCP setup file at
`Devs:NetInterfaces/ZZ9000Net`. The default is Yes only if the drawer
exists and the file does not. Choosing Yes replaces the file, including
any fixed address. With other stacks, choose No and configure
`ZZ9000Net.device`, unit 0, in the stack.

The template lets the stack choose how many IPv4 reads to queue. If you
installed the 3.0.0-rc3 template, back up `Devs:NetInterfaces/ZZ9000Net`
and change `iprequests=128` to `#iprequests=128` to use the stack default.

If pings time out during uploads to the Amiga, try `iprequests=128`.
This helped on an A4000 with AmiNetXDuo. A larger queue uses more buffers
and can make packet loss worse under sustained load, as it did with UDP
on a Zorro II A2000 running Roadshow. Compare the same transfer with
and without the setting.

Edit the existing `iprequests` line rather than adding a second one.
Leave `writerequests` unchanged. On AmiNetXDuo, run `CheckNetConfig VERBOSE`
before rebooting. Reboot after each change.

Use ZZTop's Audio page for normal audio settings. The drivers no longer read
`ZZ9K_MIX_LEVELS` or `ZZ9000AX-NOLPF`. `ENV:ZZ9K_INT2` is still available for
interrupt-conflict troubleshooting and affects both audio drivers.

### SDK runtime and AmiSSL

The SDK runtime needs SDK-service firmware. On Zorro II, with firmware,
bitstream, SDK payloads, and drivers from one release, SDK clients share one
host window. It is 16 KiB on current generation-2 layouts, which reserve the
other 48 KiB for the audio direct ring, and 64 KiB on generation 1. Accelerated
operations that run at the same time can compete for it. A generation-1 4 MiB
profile supports one bounded 224 KiB `ZZPlay` PIP source; the current
generation-2 2 MiB and 4 MiB profiles do not. Legacy 4 MiB firmware without a
layout descriptor keeps the fixed 64 KiB window, with no negotiated layout and
no PIP. Legacy 2 MiB and unknown sizes do not get this fallback. The
[SDK manual](../sdk/README.md#zorro-ii-support) lists the limits per payload.

The accelerated AmiSSL option replaces `LIBS:AmiSSL/amissl_v362.library`
(AmiSSL 5 applications) and `LIBS:AmiSSL/amissl_v41x.library` (AmiSSL 6
applications), whichever are installed. It first copies each one to a `.bak`
file, unless that backup already exists. Choose
`68020/030/040/080 or MorphOS` for 68020, 68030, 68040, or Apollo 68080, and
`68060 or Amithlon` for 68060 or Amithlon. To revert, delete the accelerated
library and rename its `.bak` file. Supported TLS work runs on the ZZ9000;
other algorithms use AmiSSL's software provider.

### ZZCapture

`ZZCapture info` and `ZZCapture observe` collect native-video timing evidence
without changing the capture phase. `phase`, `check`, `startup`, and
`calibrate` are experimental A4000/C28 diagnostics. Use them only with the
matching firmware and bitstream, run `Stack 32768` first, and read
`ZZCapture.guide`. The tool does not save `ZZ9000.CFG`.

## Release contents and local packaging

The release archive contains the `zz9000-drivers-<tag>/` drawer and its icon.
That drawer holds this manual as `ZZ9000Installer.guide` with its icon,
`ZZ9000Installer.info`, and the `ZZ9000Installer/` drawer. Driver and tool
binaries are only inside `ZZ9000Installer/`. Release packaging converts text
manuals and the installer script from repository UTF-8 to Amiga-compatible
ISO-8859-1. `tools/create-lha.sh` stops with an error if any name in the
archive is longer than 30 characters, the AmigaOS file name limit, because
extraction on the Amiga would cut it off.

The repository keeps icons and configuration templates. CI or local packaging
supplies binary payloads, generated manuals, SDK runtime files, and the
per-CPU AmiSSL builds, so a fresh clone is not an installable release. For a
local package with the same staging layout, build the required components and
run:

```sh
make package-local
```

This runs `tools/package-local.sh`, which stages the package as
`zz9000-drivers-<tag>/` and generates `Docs/ZZ9000Installer.guide` from this
file. The CI release job does the same packaging for `v*` tags.

This script does not install `zzsd.device`. It is packed into firmware
`BOOT.bin`; see [sd-boot/README.md](../sd-boot/README.md).

## Upgrades from older releases

| Older release | What the installer does |
| --- | --- |
| Settings for a `ZZ9000.card` before 2.4, which did not use `BT_MNT_ZZ9000` | Makes the two Picasso96 settings backups described [above](#picasso96). |
| `Devs:ZZ9000USBStorage.device`, which Poseidon and `zzusbhw.device` replace | Deletes it. |
| `mhizz9000.library` directly in `LIBS:` instead of `LIBS:MHI/` | Deletes the old copy. At the Expert level it asks first. |
| ZZTop in `SYS:Tools/` instead of the `ZZ9000` program drawer | Deletes `SYS:Tools/ZZTop` after installing the current copy. |
| Manuals beside the programs in `ZZ9000` | Removes the old manuals and their icons once the manuals are in `Docs`. For a component you skip, it copies the old manual if `Docs` has no copy yet. Unrelated files and manuals installed elsewhere are left alone. |
| The package overview named `ZZ9000-Drivers.guide` or `ZZ9000Drivers_Installer.guide` | Removes both old names and their icons, including the shortened FFS icon name, after installing `ZZ9000Installer.guide`. |

## Updating the installer

When adding an artifact, update both the installer script and the package
staging source:

1. Add the appropriate `(copyfiles ...)` step to
   `installer/ZZ9000Installer/Install ZZ9000`, with the release-drawer
   `(source ...)` and AmigaOS `(dest ...)`.
2. Add the matching staging step to `tools/package-local.sh` and the `release`
   job in `.github/workflows/ci.yml`.
