# WHDLoad.Audio with the ZZ9000AX driver

WHDLoad 21 can play the CD-DA tracks of CDTV and CD32 games from files
(`Audio/K` option, `resload_Audio`). The files are played by additional audio
hardware, which a plugin called `WHDLoad.Audio` drives. This folder holds a
driver that plays the tracks through the audio fabric of the ZZ9000, and the
script that builds `WHDLoad.Audio` with that driver in it.

Sources: `zz9000.s` is available under GPL-3.0-or-later or 0BSD, at your
choice. That choice applies only to the ZZ9000AX driver.
`WHDLoad.Audio.asm`, `amigus.s` and the includes belong to Wepl's
[winstalls](https://github.com/wepl/winstalls/tree/master/audio) and are
fetched when the plugin is built, at the commit in `WINSTALLS_REF`. They are
not stored here, because `whdaudio.i` and `whdload.i` do not state a licence
that allows it.

## Requirements

- WHDLoad 21.0 or newer with the option `Audio/K` set to the directory of the
  tracks, a Slave that uses `resload_Audio`, and a program that uses the level 2
  interrupt (`INTB_PORTS`). The plugin is ignored on a 68000, and needs a CPU
  with a movable VBR, so a 68010 or newer.
- A ZZ9000 on Zorro III. Zorro II is not supported.
- Firmware with the audio fabric, source-rate leases, and the
  `ZZ9K_AUDIO_RING_ACQUIRE_FLAG_IDLE_PAUSED` acquire flag (bit 2; see
  `docs/audio-fabric.md` in zz9000-firmware). There is no service flag for
  it; firmware without support returns `BAD_REQUEST`. Use `zz9k.library`
  2.44 or newer and firmware from the same release as the drivers.
- For FLAC, MP3 and Ogg Vorbis, firmware that accepts
  `ZZ9K_AUDIO_RING_ACQUIRE_FLAG_CODEC` (bit 3). Firmware that refuses this
  flag can still play WAV over a source-rate lease.
- INT2 mode of the card. WHDLoad calls the plugin from the level 2 interrupt
  only. `ENV:ZZ9K_INT2` selects INT2 whenever it exists, even if it contains
  `0` or `off`. Remove the variable from `ENV:` and `ENVARC:` to use the
  `int2` setting in `ZZ9000.CFG`.

## Track files

Name the files `track01.<ext>` to `track99.<ext>` in the `Audio/K`
directory. With codec-ring firmware, WHDLoad checks `flac`, `wav`, `mp3`
and `ogg` in that order for each track number and uses the first file it
finds. It does not try another extension if that file cannot be played.
On older firmware, WHDLoad only looks for `wav`.

The WHDLoad audio interface does not pass the file extension, so the driver
checks the file header. It accepts native FLAC, MPEG Layer III (including
files with an ID3v2 tag), and Ogg Vorbis. These are decoded on the card. AAC,
M4A, WMA and Ogg Opus are not available through the codec ring, and the
plugin does not decode them on the Amiga.

The driver converts WAV on the Amiga. It accepts:

| Property | Accepted |
|---|---|
| Format | PCM |
| Rate | 44100 Hz |
| Channels | 1 or 2 |
| Sample size | 8 or 16 bit |

Chunks other than `fmt ` and `data` are skipped, the `fmt ` chunk has to come
first, and a data size that is wrong or `0xffffffff` (a stream written to a
pipe) is cut to the size of the file. An unsupported file is skipped and the
last refusal is recorded in the trace. If the card reports a decode error, the
track ends and the lease stays open for the next track.

To convert a file for WAV playback, run
`ffmpeg -i in.mp3 -ar 44100 -ac 2 -c:a pcm_s16le track01.wav`.
A CD track takes about 10 MB per minute as 16 bit stereo WAV.

## Build

```sh
./build.sh            # out/WHDLoad.Audio
./build.sh slave      # out/audio.slave, the test Slave of winstalls
tests/run-tests.sh    # host test of the driver
make whdload-audio    # from the repository root, same as ./build.sh
```

`build.sh` runs in the m68k container of `tools/amiga-docker.sh` (GCC 16 image
with vasm) and needs network access for the winstalls fetch. It adds
`zz9000_driver` to the driver table of `WHDLoad.Audio.asm`, after the AmiGUS
driver, and `INCLUDE zz9000.s` after `INCLUDE amigus.s`. It stops if those two
lines are not found. The result is one hunk, as WHDLoad requires, and it
still drives an AmiGUS: the plugin probes its drivers in table order and uses
the first one that finds its hardware.

WHDLoad searches for the plugin by the fixed name `WHDLoad.Audio`, in `PROGDIR:`
or in the directory of WHDLoad, and calls it through the header at its start.
There is no way to load a second plugin file, and the driver table is inside the
hunk, so the driver has to be part of that file. Copy `out/WHDLoad.Audio` over
the plugin in the directory of WHDLoad.

## How it plays

`waud_init`, with the operating system active, finds the card and takes a
direct-ring lease. It tries `ZZ9K_OP_AUDIO_RING_ACQUIRE` with `CODEC` and
`IDLE_PAUSED`, slot 1 and then slot 2. On `BAD_REQUEST` for `CODEC` it
retries with a 44100 Hz stereo S16LE `SOURCE_RATE` lease and lists only WAV.
One lease serves all tracks until `waud_exit` releases it with its
generation. The firmware converts the source to its 48 kHz output.
The driver rejects grants that overlap the first 4 KiB of the card, which
holds the registers. WHDLoad maps the registers, ring and control block as
non-cacheable serialized memory while the operating system is off. During
init, the plugin flushes the first producer line with `CacheClearE` and
`CACRF_ClearD` because AmigaOS may cache the mapping. AHI and the SDK
helpers use the same call after each ring or control-line write under
AmigaOS. The firmware invalidates its cache before it copies ring data.

`waud_play` identifies the format, publishes a start marker with the codec
and byte cursor, and primes the ring. The card raises its vblank interrupt
(`ZZ_REG_CONFIG` write `0x82`, acknowledged with `0x48`), because the
audio interrupt is not available while the fabric owns the output.
`waud_irq` runs on level 2 and checks for the card's vblank bit before
servicing the lease. For each card interrupt it

1. acknowledges the card interrupt,
2. reads the firmware line of the control block (consumed cursor, generation,
   status and decode state) under its seqlock,
3. copies the next bytes of the file, or converts WAV frames to stereo S16LE,
   within the ring credit and a limit of 10,584 bytes per call, and
4. publishes the new write cursor and heartbeat, marking the final bytes
   as end of stream on a codec lease.

On a codec lease, `waud_irq` returns `WAUDIRQF_FINISHED` after the card
reports the matching stream drained, or reports a decode error. A loop starts a
new copy of the stream without discarding the end of the previous copy. The
last partial period may be padded before the next repetition. Stop and track
replacement discard the old stream and its queued audio; suspend pauses it
in place.

On a plain source-rate lease, the driver pads a WAV track to a full 20 ms
source period, or to the firmware's preroll if the track is shorter. WAV
loops repeat the samples without padding. The driver reports
`WAUDIRQF_FINISHED` after the card confirms playback of the last period,
even on older firmware that ignores stream markers.

For WAV, the driver applies volume as `(sample * volume) >> 15`, with a plain
copy at `$7fff` for 16 bit stereo. Mono is written to both channels, 8 bit is
converted from unsigned. The card applies volume for compressed tracks. The
stereo separation of the card (set in ZZTop, `audio_separation` in
`ZZ9000.CFG`) is a DSP stage after the mixer that joins Paula and the
playback of the card, so it applies to these tracks as well.

### Heartbeat

The firmware revokes a lease whose heartbeat token has not changed for 2000 ms.
`waud_irq` publishes a new heartbeat on every card interrupt. While WHDLoad has
the operating system active (it loads a track or a file) the plugin is not
called. The driver leaves nothing in the operating system that could publish a
heartbeat instead: no interrupt server, no task, no interrupt. An exec vertical
blank server that published it made the machine reset on a 68060 with WHDLoad
21.0 beta, for a reason that was not found.

The lease is acquired with `IDLE_PAUSED`, which suspends the firmware's
timeout while the producer line carries `PAUSED`. The line is `PAUSED` from
`waud_init` until the first track, after `waud_stop`, after a refused track,
after a finished track once the card has played it, and from `waud_suspend`
until `waud_resume`. `waud_resume` clears it only while a track is playing.
So the timeout runs only while a track plays and the level 2 interrupt is
served.

The card interrupt is enabled while a track is playing. `waud_play` enables
it, and after a refused file it stays enabled for the one interrupt that
reports the end. `waud_resume` enables it only if a track is playing.
`waud_stop`, `waud_suspend`, the end of a track once the card has played it,
and `waud_exit` (before anything else) disable it. WHDLoad gives the operating
system back after `waud_stop`. The plugin cannot rely on an operating system
interrupt server to acknowledge its interrupts. Even with [Picasso96 hardware
interrupts](../installer/README.md#picasso96-hardware-vblank) enabled, the card driver leaves
the source to the plugin during native video. Leaving it enabled on exit
caused a black screen with WHDLoad 21.0 beta build 7269.

The firmware can still revoke the lease, when the level 2 interrupt is masked
for 2 s or longer while a track plays, or on a fault. The driver then sees a
generation or status change in the firmware line, ends the track like a
finished one and refuses further tracks. The plugin cannot take a new lease,
because that needs the mailbox and the operating system. WHDLoad has to be
started again. The trace file says `lease lost` and the firmware status
(1 = heartbeat timeout, 2 = cursor fault).

### Limits

- On firmware that recognizes stream markers, stop or a new track discards
  queued audio for the old track. Firmware without marker support can still
  play up to about 240 ms of the old track.
- The first sound follows the card's output fill. Plain PCM leases also
  require a 23040-byte preroll.
- Playing needs the level 2 interrupt and the card interrupt together. A program
  that masks `INTB_PORTS` for longer than 2 s while a track plays loses the lease.
  A paused lease (idle, stopped, or while WHDLoad has the operating system
  active) has no timeout. If WHDLoad stops without `waud_exit` (a crash), a
  paused lease holds its slot until the next Amiga reset.
- Mono, 8 bit and a volume below `$7fff` are converted by the CPU, about 130
  cycles per frame. That is around 40% of a 14 MHz 68020 and little on a 68040
  or 68060. 16 bit stereo at full volume is copied.
- WAV is limited to 44.1 kHz. The firmware resamples compressed tracks from
  the decoded rate to 48 kHz.
- The lease occupies one of the two direct-ring slots for as long as WHDLoad
  runs, and `zz9k.library` stays open.
- The firmware admits two producers that convert (the pump and the two leases
  together). If two others convert already, for example AHI at 44.1 kHz and a
  media session at 44.1 kHz, the lease is refused and WHDLoad runs without
  audio. The trace file says so.

## Trace messages

Setup errors such as missing INT2 mode, incompatible firmware or library,
and unusable grants report the reason when WHDLoad loads the plugin. If no
supported card is found or both lease slots are busy, WHDLoad runs without
music. With `Trace` enabled, `audio: ZZ9000AX: ...` records why the probe
failed or lists the lease it took (slot, generation, capacity and addresses).
At exit:

```
audio: ZZ9000AX: tracks 4, refused 1, interrupts 1520, suspend 3, resume 3, lease intact (firmware status 0)
```

`refused` counts files the driver could not play, and `interrupts` counts
the card vblank interrupts that reached the plugin. `suspend` and `resume`
count the calls from WHDLoad. If the driver refused a file or the card
reported a decode error, the trace also shows the last refusal reason or
decode error code. See the codec ring section in
[`docs/audio-fabric.md`](https://github.com/BlitterStudio/zz9000-firmware/blob/master/docs/audio-fabric.md)
for the firmware error codes.

## Test on a card

1. Install WHDLoad 21.0 or newer from [whdload.de](https://whdload.de/) and
   copy `out/WHDLoad.Audio` into the directory of WHDLoad (`C:` by default),
   replacing the plugin there.
2. `python3 tools/make-test-tracks.py tracks` writes `track01.wav` to
   `track09.wav` (about 6 MB). Copy the folder to the Amiga as `cdda`, next to
   the Slave. The tracks are described in the header of the script.
3. Copy `out/audio.slave` (`./build.sh slave`) to the Amiga, or use the one of
   the WHDLoad developer package.
4. Set jumper J4 to INT2. Set `int2 = on` in `ZZ9000.CFG` or create
   `ENVARC:ZZ9K_INT2`, then reboot. Use matching firmware and `zz9k.library`
   2.44 or newer.
5. Start `WHDLoad audio.slave Audio=cdda Trace` from a shell, with Preload if
   the tracks should play in sequence.
6. With codec-ring firmware, convert copies of the sample tracks to FLAC,
   MP3 and Ogg Vorbis. Remove any higher-priority copies of the same track
   before testing MP3 or Ogg Vorbis. Try a loop and switch between compressed
   and WAV tracks without stopping in between.

Keys of the test Slave, and what to check:

| Key | Check |
|---|---|
| `1` | Track 1 starts after a fraction of a second, a steady 440 Hz tone. The status line shows track 1 on the main loop and in the vertical blank. |
| `space` | The tone stops. With stream-marker firmware, the queued part of the track is discarded. |
| `2`, `3` | The tone is in the left, then in the right channel only. |
| `l`, then `4` | The 1 kHz beep repeats without a gap. |
| `5` | A short click. The command returns, the callback count rises. |
| `6`, `7` | The 8 bit mono and the 16 bit mono tone play on both channels. |
| `8` | Nothing is heard, the callback count rises at once (48000 Hz is refused). |
| `9`, cursor up and down | The tone gets louder in steps, the cursor keys change the volume smoothly down to silence. |
| `c` several times, then `1` | Tracks 1, 2, ... play in sequence when the tracks are cached; the callback count rises once, after the last one. |
| `o` | The Slave saves a file, WHDLoad switches the operating system on. The sound pauses and continues afterwards. The trace file at the end shows `lease intact` and `suspend` and `resume` both counted. |
| `h` | The level 2 interrupt is masked for 2 s. The sound stops. The lease timeout of the firmware is 2000 ms, so the lease may be revoked; the trace file then shows `lease lost (firmware status 1)`. |
| `s` | The status call returns the track number while playing. |
| `q` | WHDLoad ends and releases the lease. `zz9k-fabriclease` of the firmware SDK is a proof client that takes a slot and plays a tone: while WHDLoad runs it finds slot 1 taken, after `q` it plays. |

Let track 1 play for 10 s or more without keys: the lease must stay (the trace
file shows `lease intact`), and the sound must not break up. Idle time
before the first track is covered by the paused lease, so it does not matter
whether WHDLoad calls `waud_resume` before it; the `resume` count in the trace
file tells whether it does.

## Diagnostic build

`./build.sh diag` writes `out/WHDLoad.Audio.diag`, for finding out where the
driver stops on a card. It behaves like the normal plugin and adds:

- Progress codes: characters written to `REG_ZZ_PRINT_CHR` (`0xF0`), which the
  firmware prints on its UART between its own lines. The register lies in the
  page that `waud_mem` gives to WHDLoad. The last character before a reset
  shows where the driver stopped. In `waud_init`: `C` card found and INT2
  mode, `Z` `zz9k.library` open, `L` lease taken, `O` init done. Calls from
  WHDLoad: `R` `waud_resume`, `S` `waud_suspend`, `v` `waud_volume`, `P`
  `waud_play`, `T` `waud_stop`, `X` `waud_exit`, and `+` when the card
  interrupt is about to be enabled (written directly after it). In
  `waud_exit`: `D` card interrupt disabled, `E` lease released, `F` library
  closed. In the level 2 routine, for the first 300 codes only: `i` entry, the
  card status word as four hex digits and a blank, `a` acknowledged, `c`
  reading the credit line, `p` publishing and `e` end.
- Files in `ENV:` that switch parts off, checked in `waud_init`:
  `ZZ9K_WA_NORESUME` (`waud_resume` does not enable the card interrupt),
  `ZZ9K_WA_NOIRQ` (`waud_irq` returns at once; use it with NORESUME, otherwise
  nothing acknowledges the card) and `ZZ9K_WA_NOARM` (the card interrupt is
  never enabled). `echo "" >ENV:ZZ9K_WA_NOARM` creates one. The trace file
  shows the switches as a number (1 = NORESUME, 4 = NOIRQ, 8 = NOARM).

## Host test

`tests/run-tests.sh` assembles `zz9000.s` with `tests/harness.s` into a flat
blob and runs it under qemu-m68k together with `tests/zz9000_audio_test.c`.
The C program provides exec, `expansion.library`, `dos.library`,
`zz9k.library` and a model of the lease in the firmware: seqlock reads of the
producer line, generation, write cursor distance, the 2000 ms heartbeat
timeout, PCM consumption in 20 ms periods, and a codec ring with byte
credits and a separate drain delay. The model checks compressed bytes and
markers without decoding the audio. It covers:

- every refusal path of `waud_init` and the cleanup after it, the memory list,
  the driver table and the first publication of the producer line;
- the audio the model consumes against a reference conversion, for 8 and 16
  bit, mono and stereo, several volumes, long and word aligned samples, tracks
  that wrap the ring many times, and interrupt rates of 20, 50 and 60 Hz;
- volume changes in the middle of a track, loops, stop, replacing a track, a
  sequence of tracks, tracks shorter than the preroll and than one period;
- the WAV parser with valid, odd and damaged files, and the files written by
  `tools/make-test-tracks.py`;
- codec negotiation and extension order, MP3, FLAC and Vorbis bytes across
  ring wrap, EOS and drain, a looping stream, stop and replacement into WAV,
  corrupt file recovery, and refusal of Ogg Opus and unknown files;
- the order of calls when WHDLoad quits (a track playing, stopped, suspended,
  resumed, finished): the card interrupt is disabled before the driver does
  anything that needs the operating system;
- that the driver leaves no interrupt server in exec, a lease that stays paused
  with no heartbeat for 10 s while the operating system is active or before the
  first track, loss of the lease by status and by generation, a torn firmware line, a
  stalled consumer, interrupts that are not the card's;
- that every entry point keeps `d2-d7` and `a2-a6`.
- that, after init, the driver touches only the pages of the board that it has
  declared in `waud_mem` (the other pages of the board are made inaccessible
  while a call runs, like the page tables WHDLoad builds on a 68040 or 68060).

The model is written from `docs/audio-fabric.md` and `audio_fabric_lease.c` of
zz9000-firmware. It does not replace a run on a card.

```sh
tests/run-tests.sh     # exit status 0 when all checks pass
```

It needs Docker for the vasm step and for the m68k Linux compiler and qemu
(`HARNESS_IMAGE`, default `ubuntu:24.04`), or `m68k-linux-gnu-gcc` and
`qemu-m68k` on the PATH.
