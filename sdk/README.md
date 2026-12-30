# SDK runtime payloads

The drivers release includes selected end-user components built from the [`sdk/`](https://github.com/BlitterStudio/zz9000-firmware/tree/master/sdk) subtree of the firmware repository. They require matching SDK-service firmware. `zz9k.library` is the AmigaOS gateway to that service ABI; the remaining payloads use it to access image, audio, compression, crypto, and media services.

| Payload | Installer destination | Purpose |
| --- | --- | --- |
| `zz9k.library` | `LIBS:` | AmigaOS gateway for SDK firmware services and the board's mailbox. |
| `aar.library` | `LIBS:` | AAR client library: claims, loads, starts and stops apps on the ARM cores and keeps their leases alive. |
| `mpega.library` | `LIBS:` | Replacement MPEGA library that decodes MP3 on the card. When the card cannot decode a stream it uses `LIBS:mpega-software.library`, where the installer keeps the software `mpega.library` it replaced. |
| `zz9k-picture.datatype` | `SYS:Classes/DataTypes/` | Picture DataType that decodes JPEG, PNG, and WebP on the card. |
| `zz9k-sound.datatype` | `SYS:Classes/DataTypes/` | Sound DataType that decodes MP3, FLAC, and Ogg Vorbis on the card and plays them through the system `sound.datatype`. |
| `ZZ9000-JPEG`, `ZZ9000-PNG`, `ZZ9000-WebP`, `ZZ9000-MP3`, `ZZ9000-FLAC`, and `ZZ9000-OggVorbis` descriptors | `SYS:Storage/DataTypes/` | Inactive DataType descriptors for explicit installation. |
| `zz9k-info`, `zz9k-services` | `C:` | Board and service diagnostics. `zz9k-info --boards` lists every ZZ9000 in the machine with its bus, AutoConfig address and aperture size. `zz9k-services --check-release` runs the SDK release check. |
| `ZZView` and `ZZView.info` | `SYS:Utilities/ZZ9000/` by default | Workbench picture viewer. The ZZ9000 decodes JPEG, PNG and WebP. The viewer tries installed picture DataTypes for other files or when the card cannot display a picture. |
| `zz9k-mp3` | `C:` | Low-level MP3 decode and transport diagnostic. |
| `zz9k-cryptobench` | `C:` | Crypto-offload benchmark. |
| `zz9k-archive` | `C:` | Lists, tests and extracts archives. [ZZTop](../ZZTop/README.md#updating-online) uses it to unpack driver updates. It sends supported LHA files to the card for decompression and decodes the rest on the Amiga CPU. |
| `zz9k-blockstore` | `C:` | Makes, lists, protects and removes the block stores in `AAR/BLOCK` on the card's SD card, the disk images that ARM apps open through the AAR block storage calls. Requires AAR API 0.7 or later. Its manual installs as `zz9k-blockstore.guide`. |
| `aar-run` and `aar-run.info` | `C:` | Reference launcher for trusted ARM apps: it serves an app's files, console, display, audio and input. Its manual installs as `aar-run.guide`. |
| `ZZPlay` and `ZZPlay.info` | `SYS:Utilities/ZZ9000/` by default | Workbench media player for MPEG-1/2 (Program and Transport Streams), WebM and animated WebP video and MP3, FLAC and Ogg Vorbis audio, with an ARexx port for scripts. The installer lets you select the parent drawer. |

The installer removes `C:zz9k-view` after installing `ZZView`. Update any
scripts or picture icons that used the old name. The default path for a
picture icon's Default Tool is `SYS:Utilities/ZZ9000/ZZView`.

Double-click `ZZView` to choose pictures or give it filenames from the Shell.
Project > Open (`O`) loads a new selection. View > Actual Size (`1`)
shows the original pixels. Roll the wheel to zoom around the pointer or
use `+` and `-` to zoom around the center. Uncheck View > Wheel Zoom to
scroll vertically with the wheel instead. To pan, hold the left button
and drag the picture, use the scrollbars or press the arrow keys.
Press `F` to fit the picture to the window again. Space and Backspace
step through the selection.

Return toggles fullscreen. With two or more pictures, `S` starts or
stops a slideshow in either view. Choose the delay in the Slideshow menu
(default 5 seconds). Esc leaves fullscreen or closes the normal window.
`Q` quits in either view.

`DataType` in the title tells you how the viewer opened the file. On
Zorro III, the ZZ9000 can still zoom and pan an opaque DataType picture
if the DataType supplies RGB pixels and the Picasso96 screen matches the
card's framebuffer. Masked and transparent pictures stay in software.
The viewer also keeps the software bitmap in case a card draw fails.

## Scrolling pictures in MultiView

You can keep AmigaOS `picture.datatype` 47.19. With `zz9k-picture.datatype`
42.154, MultiView can scroll RGBA PNGs quickly when every pixel is opaque.
On a 32-bit Workbench screen, the DataType keeps alpha blending enabled
if even one pixel uses transparency.

Opening a picture larger than the window can take longer. When Picasso96
puts the bitmap in graphics memory, the card can copy the visible area
as you scroll.

## Build and package

`sdk/build.sh` reads `SDK_REF` and uses `ZZ9000_SDK`, a sibling `zz9000-firmware/sdk` checkout, or a clone in `sdk/work/zz9000-firmware`. Unless `SDK_SKIP_BUILD=1`, it runs the SDK's `scripts/build-m68k-amigaos.sh` and `scripts/package-m68k-amigaos.sh --skip-build`, then copies the selected payloads to `sdk/out/` in installer layout. `SDK_REF` holds the pinned firmware commit.

To use a newer SDK revision, update `SDK_REF`, rebuild with `sdk/build.sh`, and follow the SDK's [`docs/zz9k-release-smoke.md`](https://github.com/BlitterStudio/zz9000-firmware/blob/master/sdk/docs/zz9k-release-smoke.md). Keep the SDK revision synchronized with driver code that consumes SDK headers or allocation flags.

## App runtime

The ZZ9000 app runtime implements AAR API 0.9. The launcher `aar-run` calls the
AAR client library `aar.library`. The firmware SDK builds `aar.library` from
aar's `client/src/` and its own `sdk/amiga/src/aar_zz9000.c`, and packages it
with `aar-run`. The library claims an app, loads and starts it and keeps its
lease alive; `aar-run` serves its requests.

On slow launches, `aar-run` shows how much of the ELF it has read. Install
the supplied `aar.library` (revision 4) or later for this progress bar.
With an older library, the bar shows activity only. The `SPLASH` option in
`aar-run.guide` controls when the window opens.

The ZZ9000 app runtime requires:

- a Zorro III board with firmware that has the AAR queue transport;
- `zz9k.library` revision 36 or later, which `aar.library` uses only to reach
  the board's mailbox;
- `mmu.library` 41 or later, to map the card's shared buffers
  cache-inhibited. The 68EC030 of some A4000/030 models has no MMU and does
  not need it: `aar.library` sets one of the CPU's access control registers
  instead. The 68EC040 and 68EC060 are not supported.

See the
[aar-run manual](https://github.com/BlitterStudio/aar/blob/main/client/run/README.md),
installed as `aar-run.guide`, for launcher behaviour. Use the matching BOOT
image to open multiple AAR windows and to select several pictures in Image
Viewer's file requester. A drivers-only upgrade over public RC2 still leaves
both features unavailable. See the firmware's
[app interface](https://github.com/BlitterStudio/zz9000-firmware/blob/master/docs/app-runtime.md#app-interface)
for display and requester behaviour.

To reduce tearing and missed refreshes in unscaled Workbench windows,
install `aar-run`, `aar.library` and the matching BOOT image together.
The launcher uses recent copy times to decide whether it can still update
the window in the current refresh. If locking the window takes too long,
it releases the locks and tries again. The firmware copies wide rows
faster and can prepare large copies even while the second ARM core draws
the next frame.

For apps running at 30 fps on a 60 Hz screen, `aar-run` tries to keep
each frame on screen for two refreshes. In large windows, it can also
avoid delaying a frame when the previous copy slowed down while writing
pixels. The launcher estimates how soon the card can write the first
pixel and checks separately that it can finish the last row in time.
A late wake can still delay a frame.

This `aar.library` works with cards reporting AAR API 0.6 through 0.9.
The BOOT image determines which apps the card can run:

- API 0.7 or later is required for generated code, block stores and palette
  changes that wait for a flip (firmware [#461](https://github.com/BlitterStudio/zz9000-firmware/pull/461)).
  On older firmware, `zz9k-blockstore` reports `this firmware has no block stores`.
- Apps that use packed relocations (`DT_RELR`) need API 0.8 or later
  in both the library and the BOOT image (firmware
  [#488](https://github.com/BlitterStudio/zz9000-firmware/pull/488)).
- API 0.9 adds optional render-ahead support (firmware
  [#499](https://github.com/BlitterStudio/zz9000-firmware/pull/499)).
  In an unscaled Workbench window with two shared buffers, Image Viewer
  can draw the next frame while the card copies the current one. If the
  window lacks `AAR_DISPCAP_RENDER_AHEAD`, Image Viewer waits for the copy
  to finish before drawing again.

The API 0.7 and 0.8 libraries can still run older apps on API 0.9 firmware.
If you have the API 0.6 library, update the drivers before installing a
newer BOOT image. That library can only claim a card running API 0.6.

The SDK package also holds `libaarserve.a` in `Developer/Lib/` and its header
`libraries/aar_serve.h` in `Developer/Include/`, for programs that embed the
serving loop of `aar-run`. The installer does not ship them. The serving loop
is described in the aar
[serve API](https://github.com/BlitterStudio/aar/blob/main/docs/aar-serve-api.md),
the client library in its
[client API](https://github.com/BlitterStudio/aar/blob/main/docs/aar-client-api.md),
and apps for the ARM cores in the
[developer guide](https://github.com/BlitterStudio/aar/blob/main/docs/aar-developer-guide.md).

## Zorro II support

Current generation-2 2 MiB and 4 MiB Zorro II layouts provide a shared 16 KiB CPU-visible host window. Generation 2 reserves 48 KiB of the former 64 KiB window for the audio direct-ring grant. Generation 1 used a 64 KiB host window on 2 MiB and 4 MiB layouts; descriptor-absent legacy 4 MiB stacks retain that layout. A driver update alone does not change the acknowledged generation.

| Payload or operation | 2 MiB | 4 MiB | Current behavior |
| --- | --- | --- | --- |
| `mpega.library` | No | No | Its compact PCM ring is 32 KiB, followed by 16 KiB of feed staging. Neither current layout has a 32 KiB host window, so streams decode through `LIBS:mpega-software.library` when it exists. |
| ZZPlay with AHI | No | No | The compact AHI path requires a 32 KiB PCM ring and 16 KiB staging buffer. |
| ZZPlay card-local streaming | Limited | Limited | Card-local PCM and compressed rings use up to 16 KiB of host-window staging and require an otherwise free window. |
| `ZZView` direct JPEG, PNG and WebP decoding | No | No | The direct decoders need a 32 KiB host-window buffer. Picture DataTypes can still work. |
| `zz9k-picture.datatype` | Limited | Limited | Input staging is capped at 24 KiB and output tiles at 32 KiB. The accelerated path requires allocations that fit the remaining window. |
| `zz9k-archive` streamed decode, test, and extract | Yes | Yes | Input and output share `min(48 KiB, host window)`. A 16 KiB profile starts with 8 KiB chunks and retries a failed pair allocation down to 4 KiB. |
| Accelerated `amissl.library` | Yes | Yes | Hardware algorithms need a 32-byte host-window probe. Scratch buffers are 16-byte aligned and grow to the requested size. |
| ZZPlay MPEG Program Stream and Transport Stream video/PIP | No | No | Current code accepts only an acknowledged generation-1 PIP layout. A legacy 4 MiB pool of 224 KiB fits 352x288 YUY2 (202,752 bytes) and rejects 640x360 (460,800 bytes). |
| Picasso96 hardware PIP | No | Yes | Uses the 224 KiB source pool on an acknowledged 4 MiB layout. A 352x288 YUY2 source fits; 640x360 does not. Verified with `Picasso96API.library` 2.487 in Amiberry. ZZPlay uses its own SDK video path. |
| `zz9k-inflate`, `zz9k-mp3`, crypto diagnostics, `zz9k-smoke`, and plain `zz9k-jpeg <file>` | No | No | These paths use a legacy default shared allocation. On Zorro II, use adapted clients or `zz9k-jpeg --fb`. |

The host window is shared across clients. Keep firmware, bitstream, SDK payloads, and drivers in one release set. Run `zz9k-info` after boot, confirm that the aperture is active and the layout is acknowledged, then inspect the host-window counters when clients run together.

The SDK's [Zorro II service documentation](https://github.com/BlitterStudio/zz9000-firmware/blob/master/sdk/docs/zz9k-zorro2-services.md) contains the full support matrix and recorded hardware results.
