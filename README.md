# kanofw

From-scratch firmware for the Fosi Audio DAP Neo (Rockchip RKnano, 2x Cortex-M3).
Every line in `src/` is written for this project. Nothing is copied from Fosi's firmware or from NeoPod; NeoPod was read only for hardware facts (register addresses, pin numbers, the panel init sequence).

| Home | Album | Now Playing |
|---|---|---|
| <img src="assets/screenshots/home.png" width="240" alt="Home: Albums, Artists, Genres, Recent and Favorites in a row, then the album list"> | <img src="assets/screenshots/album.png" width="240" alt="Album page: Shuffle, Add to favorites, numbered songs"> | <img src="assets/screenshots/now-playing.png" width="240" alt="Now Playing: cover, title, artist, status icons, format, seek bar, Up next"> |

| Lock screen | Settings | Equalizer |
|---|---|---|
| <img src="assets/screenshots/lock.png" width="240" alt="Lock screen: full-width cover, Scroll to unlock, title and seek bar"> | <img src="assets/screenshots/settings.png" width="240" alt="Settings: Brightness, Equalizer, Bluetooth, USB file transfer"> | <img src="assets/screenshots/equalizer.png" width="240" alt="Equalizer: bands with frequency, gain and Q"> |

Screens are rendered on a PC from the firmware's own UI code with a sample library (`python tools\ui_preview.py`).

## Status

**1.0-beta** (build V237). Beta means: every feature below is built and passes the PC checks, but the
builds since V205 have had little listening time on a player. Keep the stock image at hand (see
[Back to stock](#back-to-stock)).

| Area | State |
|---|---|
| Formats | FLAC (8-24 bit, 44.1 to 192 kHz), WAV (PCM 8/16/24/32-bit), Apple Lossless and AAC-LC in `.m4a`, MP3 |
| Library | Up to 5,000 songs, 1,024 albums, 512 artists; saved on the card, rescanned only when files change |
| Browsing | Albums, Artists, Genres, Recent, Favorites, All songs, `.m3u` playlists, letter picker, Up next queue |
| Playback | Gapless, shuffle, repeat, seek, resume after power-off, ReplayGain, 10-band EQ with preamp, high/low gain |
| Outputs | Headphone jack, Bluetooth headphones, USB DAC |
| Screens | Now Playing, lock screen with full-width cover, Settings, Diagnostics |
| Power | Screen timeout, sleep timer, auto power-off, low-battery shutdown |
| Text | Latin built in; Japanese, Chinese, Korean, Cyrillic and Greek with `extra.fnt` |

Known issues in this beta:

- Crackling has been heard on the first song after power-on, suspected with 24-bit / 96 kHz files. Not yet pinned down.
- All songs, a genre, a playlist and the queue show at most 1,024 songs.
- FLAC above 48 kHz is decoded on the first core, so scrolling can stutter the audio with those files.
- Not supported: Ogg/Opus, HE-AAC, FLAC inside MP4, more than two channels, interlaced or 16-bit PNG covers, CMYK JPEG covers.
- The player never creates files: `kanofw.sav` and `kanofw.lib` must be on the card (the installer copies them, see [Install](#install)).

Seeking is approximate: it jumps by file position, then plays from the next frame. The DAC stays powered while paused.

Album art comes from the picture embedded in an album's first track. If that is missing or can't be decoded, a `cover.jpg`, `folder.jpg` or `front.jpg` (or `.jpeg`, `.png`, any case) in the song's folder or its parent folder is used. Baseline and progressive JPEG and non-interlaced 8-bit PNG (up to 1600 px wide) are decoded; anything else shows a coloured placeholder. One cover is kept in memory at 240 px, for Now Playing and the lock screen; it appears about 2 seconds after a song starts.

## Controls

The player has a scroll wheel, an **OK** button, **VOL+** and **VOL-**, and **Power**. What a key does
depends on the screen.

### Lists and menus (Home, All songs, Playlist, Settings, album pages)

| Key | Action |
|---|---|
| Wheel | Move up and down |
| OK tap | Open or select the highlighted row |
| OK double press | Go back one screen. On a tab's first screen: jump to the bottom bar, and back |
| OK hold | Open Now Playing |
| OK hold on a song | While music is playing: play that song next. Hold again: move it to the end of the queue |

On Home, OK on the category row moves to the next category, an OK double press returns to that row
first, and OK hold on it (with Albums or Artists shown) opens the letter picker: turn the wheel to a
letter, OK to jump, double press to cancel.

### Now Playing

| Key | Action |
|---|---|
| Wheel | Seek. The first step shows a marker on the seek bar, each further step moves it 5 s, and the song jumps there 0.8 s after the wheel stops. Turn back to the start to cancel |
| OK tap | Play / pause |
| OK double press | Open the menu: Add to favorites, Shuffle, Repeat, Up next, the album's songs |
| OK hold | Close Now Playing |

### Lock screen and screen off

| Key | Lock screen | Screen off |
|---|---|---|
| Wheel | Keep turning (18 clicks, either way) to unlock | Nothing |
| OK tap | Play / pause | Play / pause |
| OK double press | Next song | Next song |

### Volume keys (every screen)

| Key | Action |
|---|---|
| VOL+ / VOL- tap | Volume |
| VOL+ hold | Previous song |
| VOL- hold | Next song |

The volume changes when the key is released, so a hold never also changes the volume. With no music
loaded there is nothing to skip, and holding a volume key changes the volume continuously.

### Power

| Key | Action |
|---|---|
| Power tap | Screen off. Tap again: lock screen |
| Power hold 1.5 s | Power off |

### Wheel speed

One row per two wheel clicks. Settings → **Wheel speed** changes that: Normal (two clicks), Slow
(three) or Fast (one). A fast spin (10 rows at 12 per second or more) moves a page of 6 rows per
step; pause to return to single rows.

The Now Playing screen shows the volume and battery at the top, the
cover, title and artist, the shuffle / repeat / favourite state with the format beside it (for example
"FLAC 24/96" or "MP3 256k"), the seek bar with position and length ("0:21 / 3:34", plus "Paused"), and
the next song at the bottom. The seek bar is in the accent colour while playing and white when paused.
Nothing on the screen is selectable: every action is on a key.

The lock screen shows a small lock, the volume (speaker icon and number) and the battery at the top, the whole cover edge to edge (240 px, uncropped) with a "Scroll to unlock" pill over its lower edge, then "title • artist" and a progress bar for the song.

At power-on the name "kanofw" fades in for about 0.7 s before the library loads.

The top bar of Home, All songs, Playlist and Settings shows the screen title and, from the left: play
status (when a song is loaded), headphone gain (Lo or Hi), volume, Bluetooth and the battery. On a
long title the gain label gives way first.

## Screens

Every list is one vertical column of text rows; album art appears only in Now Playing and on the lock
screen. The bottom bar has four tabs:

- **Home**: the categories side by side on top (the current one in a pill), then the list. Pressing OK on that row moves to the next category:
  Albums, Artists, Genres, Recent (recently played), Favorites, then back to Albums. Artists open a list of
  their albums, albums and genres open their songs. Favorites lists liked albums, then liked songs.
- **All songs**: Shuffle all (1,024 songs picked evenly from the whole library), then every song (the first 1,024).
- **Playlist**: the `.m3u` and `.m3u8` files on the card.
- **Settings**.

Album, artist, genre and playlist pages start with a Shuffle row; pressing OK on a song plays the
list from there. OK hold opens or closes Now Playing.

## Layout

| Path | Contents | Runs on |
|---|---|---|
| `src/board/` | Startup, GPIO, timing, LCD, keys, main loop, input test | Device only |
| `src/fs/` | Read-only FAT16/FAT32/exFAT reader (UTF-8 names), SD card identification protocol | Device and PC |
| `src/library/` | Library indexer: scans the card, reads tags, groups albums, artists, genres | Device and PC |
| `src/media/` | Tag reader; FLAC, ALAC, AAC, MP3 and WAV decoders; JPEG and PNG cover decoders; EQ, ReplayGain, the audio ring | Device and PC |
| `src/core1/` | The FLAC decoder image for the second core (`kanofw.c1`) | Device only |
| `src/bt/`, `src/usb/` | Bluetooth link and USB mass storage / USB DAC | Device and PC |
| `src/ui/` | Graphics, fonts, app state, screens, play queue, button gestures | Device and PC |
| `assets/fonts/` | Inter (OFL-1.1), Material Icons (Apache-2.0) and Roboto (Apache-2.0, used only for `extra.fnt`); licenses included | Source for `tools/make_fonts.py` |

## Install

You need a Windows PC with [Python 3.8+](https://www.python.org/downloads/), a USB-C data cable and a
way to put the player's SD card in the PC. Flashing replaces Fosi's firmware;
[Back to stock](#back-to-stock) undoes it.

1. **Download** `kanofw-1.0-beta.zip` from the [1.0-beta release](https://github.com/rizukikano/kanofw/releases/tag/1.0-beta)
   and unzip it.
2. **USB driver (once per PC)**: install Rockchip's **DriverAssistant** (v5.x, `DriverInstall.exe` →
   Install Driver), from the `drivers` folder of the
   [restore tool](https://github.com/danielNZ27/Fosi-Dap-Neo-firmware-restore-tool/tree/main/drivers).
3. **Double-click `Install kanofw.cmd`**. The installer window opens (without Python it opens
   python.org instead). Then:
   - **Copy the card files**: put the SD card in the PC, pick its drive, press **Copy**.
   - **Flash the player**: press **Flash**, power the player off, unplug USB, hold **VOL+**,
     **VOL-** and **OK**, plug in USB and release after 3-5 seconds. The screen stays black and
     flashing starts by itself: both firmware slots are written, read back and compared, then the
     player restarts. A mismatch stops before the restart.
4. Unplug USB, put the card back in the player, press the **reset** pinhole, press **Power**.

"kanofw" fades in, then the card is scanned once (this takes a while for a large library) and saved
to `kanofw.lib`; later starts load that file instead. The bottom of Settings shows `kanofw V237`.

**Updating** is the same steps with the new zip. Copy keeps `kanofw.sav` (settings, likes, resume
point) and `kanofw.lib` already on the card and replaces only the files that changed. The player
itself can stand in for a card reader: Settings → **USB file transfer**, then pick its drive.

If the window says the player is plugged in but has no driver, step 2 is missing.
Without a window: `python flasher.py --card E:\ --cli kanofw-1.0-beta.IMG`. The flasher only accepts
DAP Neo images (1,048,580 bytes, `Rockchip`/`RKnanoFW` header).

### Card files

The installer copies these from the zip's `sdcard` folder to the root of the card (FAT16, FAT32 or exFAT),
next to your music:

| File | Size | Needed for |
|---|---|---|
| `kanofw.sav` | 8 KB | Settings, likes, Recent, EQ, resume point. Without it nothing is saved |
| `kanofw.lib` | 512 KB | The saved library. Without it every start rescans the card |
| `kanofw.c1` | 6 KB | FLAC decoding on the second core. Without it FLAC still plays, on the first core |
| `extra.fnt` | 4.5 MB | Japanese, Chinese, Korean, Cyrillic, Greek. Without it those show as `?` |

### Back to stock

1. Download the community [Fosi DAP Neo Firmware Restore Tool](https://github.com/danielNZ27/Fosi-Dap-Neo-firmware-restore-tool)
   ([release page](https://github.com/danielNZ27/Fosi-Dap-Neo-firmware-restore-tool/releases/latest)).
   It already contains Fosi's stock image `DP3_V137.img`. Newer official firmware is on
   [Fosi Audio's website](https://fosiaudio.com).
2. Enter recovery mode as in step 3 of [Install](#install).
3. Run `python restore-stock.py` in the tool's folder (no argument flashes the bundled `DP3_V137.img`).

`flasher.py` cannot do this: it takes only 1 MB kanofw images, and the stock image is 13 MB. The tool
and the stock image are not part of this project.

Recovery mode kept working after every image that failed to boot during development, so a bad flash
has always been recoverable this way.

## Build

Needs `arm-none-eabi-gcc` (found in `..\toolchains\xpack-*` or on `PATH`) and Python 3.8+.

`python build.py --standalone --version 237` writes `out\DP3_V237_standalone.IMG` and the card files in
`out\sdcard\`. The standalone container (`tools/pack.py`) contains no Fosi file and is the only one
with room for the current code. `python tools\release.py --version 237 --name 1.0-beta` then packs
the release download, `out\kanofw-1.0-beta.zip`.

Regenerate fonts and icons after changing `tools/make_fonts.py`: `python tools\make_fonts.py`. From a
checkout, `python tools\flasher.py` opens with the newest image in `out/` and the card files in
`out\sdcard\` already chosen.

## SD card

- Music: FLAC, MP3, WAV or M4A (Apple Lossless, AAC) anywhere on a FAT16, FAT32 or exFAT card, up to 8 folders deep.
- The four kanofw files go in the root (see [Install](#install)); `kanofw\extra.fnt` and `kanofw\kanofw.c1` also work.
- `extra.fnt` is rebuilt with `python tools\make_extra_font.py` (Roboto, Apache-2.0; Noto Sans CJK JP, OFL-1.1).
- `kanofw.c1` must match the firmware's protocol version; a mismatched file is ignored and FLAC is decoded on the first core. Copy it again whenever a release notes a new protocol.

## Checks on the PC

All use `zig cc` from `..\toolchains\.venv` (`pip install ziglang`).

| Command | What it checks |
|---|---|
| `python tests\run_unit.py` | Play queue (shuffle, repeat, skip), OK-button tap/double/hold with debounce, text formatting, SD card identification against a simulated card |
| `python tests\test_fat.py` | FAT16, FAT32 and exFAT reader against generated disk images, including Unicode names and fragmented files (78 cases) |
| `python tests\test_tags.py` | Tag reader: FLAC Vorbis comments and pictures, ID3v2.2/2.3/2.4 (Latin-1, UTF-16, UTF-8), ID3v1, MP3 Xing/CBR duration, WAV; ~380 truncated or corrupted files with no out-of-range read |
| `python tests\test_index.py` | Library indexer on FAT32 and exFAT images: album grouping, disc/track order, compilations, untagged files, hidden folders, full-index truncation |
| `python tests\test_jpeg.py` | JPEG decoder against Pillow: all chroma layouts, every reduction factor, odd sizes, grayscale, restart markers, ~440 corrupted files |
| `python tests\test_flac.py` | FLAC decoder against libFLAC output, sample for sample: every compression level, 8/16/24-bit, mono/stereo and all stereo modes, 22-192 kHz, silence, clipping, wasted bits, damaged frames, ~360 corrupted files |
| `python tests\run_unit.py` (test_pcm_ring) | The audio ring: interleaving, wrap, full and underrun handling, flush, frame counting |
| `python tests\run_unit.py` (test_save_file) | Saved state: round trip, newest copy wins, interrupted or garbled writes keep the previous copy, never writes outside the file |
| `python tests\test_alac.py`, `tests\test_m4a.py` | Apple Lossless: packets and whole `.m4a` files against ffmpeg, bit for bit (16/24-bit, mono/stereo, 44.1-96 kHz, index before or after the audio, start at any packet, real files, damaged packets) |
| `python tests\test_aac.py` | AAC-LC decoder against ffmpeg (within 1 of 65536 steps): 8 sample rates, mono/stereo, 24-320 kbit/s, M/S, intensity, TNS, noise substitution, every codebook and window type, 14 MP4 layouts, seek, real files, ~450 damaged files |
| `python tests\test_flasher.py` | Flasher against a simulated player: both slots written and read back, Rockusb command layout, a read-back mismatch or refused write stops before the restart, wrong files refused. Card file copy: a fresh card gets all four, an update keeps `kanofw.sav` and `kanofw.lib`, unchanged files are not rewritten, files in `kanofw\` are updated there |
| `python tests\test_wav.py` | WAV reader against libsndfile, sample for sample: 8/16/24/32-bit, mono and stereo, the extensible header, extra chunks, seek, float and ADPCM refused, 200 damaged files |
| `python tests\test_mp3.py` | MP3 decoder against mpg123 (within 2 of 65536 steps): all nine sample rates, mono, short blocks, CBR/VBR/ABR, ID3 skip, seek, truncated and corrupted files. Intensity stereo and mixed blocks are implemented but no encoder here produces them, so they are untested. |
| `python tests\test_png.py` | PNG decoder against a numpy model of the same box filter: every colour type, all five row filters, stored/fixed/dynamic blocks, split IDAT chunks, abort, truncated and corrupted files |
| `python tests\test_covers.py` | Cover cache: load on demand, missing and unsupported covers, abort and retry, visible covers never evicted |
| `python tools\ui_preview.py` | Drives the real UI code through scripted key presses, saves screenshots to `build\preview\`, fails if strip rendering differs from whole-frame rendering |

Run them with `..\toolchains\.venv\Scripts\python.exe`.

## Memory map

| Region | Address | Size |
|---|---|---|
| Entry vector (`.data`) | `0x03004000` | 8 B |
| `.bss` | `0x03004008` | up to `0x0304C000` |
| Code and vectors | `0x03050000` | `0x38000` max: images whose code ends above `0x03088000` do not boot (V185-V187); standalone image only; the stock slot holds `0x29C14`) |
| Library names (`.high_ram`) | `0x0308E000` | 64 KB: album, artist and genre names. Song titles live in `kanofw.lib` |
| Stack top | `0x03004000` | grows down |
| Core 1 RAM (`0x01000000`) | `0x01000000` | 384 KB: start-up words for core 1 (256 B area), the cover at 240 px (113 KB), the audio ring (8 DMA blocks, 128 KB: 371 ms at 44.1 kHz, 170 ms at 96 kHz), the two decode output buffers (36 KB), library index, then the core 1 FLAC decoder at `0x01059400` and its control block at `0x0105FF00` |

Initialised mutable globals are not allowed: there is no `.data` copy at startup, and the linker script rejects them.

## Battery display

Settings → **Battery display** (tap to cycle): Icon and % (default), Icon only, Percent only or Hidden. Percent only shows the number in green while charging and in red at 15% or less. The choice is saved in `kanofw.sav` and applies to every screen, including the lock screen. The Bluetooth symbol stays visible when the battery is hidden.

## Lock screen

Tapping Power turns the screen off; tapping it again shows the lock screen. With music queued it shows
the cover, title, artist and the seek bar. Unlocking takes 18 wheel clicks in either direction; a bar
shows the progress and resets after 2.5 s without scrolling. After unlocking, the wheel does nothing
until it has been still for 0.4 s, so the clicks left over from unlocking do not seek the song or
move the list. The keys are listed under [Controls](#lock-screen-and-screen-off).

## Settings screen

The **Settings** tab, fourth in the bottom bar. Brightness: tap the row, turn the wheel (10
levels, PWM on the backlight pin), tap or double-press OK to finish. Equalizer: a 10-band parametric EQ (low shelf, eight peaks, high shelf; by default 31 Hz to 16 kHz an octave apart). On a band, each tap moves to frequency (20 Hz to 20 kHz in third-octave steps), gain (-12 to +12 dB) and Q (0.5 to 4.0); the wheel changes the highlighted value. **Preamp** (0 to -12 dB, tap then turn the wheel) lowers the level before the bands. While any band has a non-zero gain, the level also drops by the largest boost plus half of the other boosts, and by at least 3 dB, so that boosts do not clip; a flat EQ leaves the sound untouched. Each active band costs some CPU (about 3.5% at 44.1 kHz and 8% at 96 kHz), so many active bands on a 96 kHz song can make it stutter. Settings and presets saved by the 5-band EQ load into bands 1-4 and 10. Liked albums: on an album page the "Add to favorites" row adds or removes the album; liked albums are listed under Home → Favorites and saved with the liked songs. Accent colour: tap the row to step through Red, Orange, Green, Teal, Blue, Purple and Pink; it is saved. Battery level, voltage and
charging state are shown there and as a small gauge in the top-right corner of the main screens.
The battery percentage comes from the voltage (averaged over 32 readings), so it moves a little
under load. Below the last row, keep turning the wheel to scroll on to the Battery, Library (songs,
albums, artists, name memory left) and About (firmware version) sections.

## Bluetooth

Settings → **Bluetooth**. Turn it on, choose **Search for devices**, put the headphones in pairing
mode and pick them in the list. Paired devices are saved (up to 6, in `kanofw.sav`) and the player
reconnects to them after power-on while Bluetooth is on. While connected, music goes to the headphones
(the player's own DAC is switched out); the volume keys then work digitally, so the headphones'
own volume still applies. The Bluetooth module does the A2DP work itself; the firmware only sends it
short serial commands and hands it the same I2S audio. Pausing fades the sound out in about 15 ms.

A Bluetooth symbol sits left of the battery level in the top bar: grey while Bluetooth is on,
white while headphones are connected, absent when it is off.

## USB file transfer

Settings → **USB file transfer** (plug the cable in first). The player shows up on the computer as
a USB drive holding the SD card (full speed, about 1 MB/s at best; writes are slower because each
512-byte sector is written on its own). Eject the drive on the computer, unplug, or hold OK for one
second to finish; the player then rescans the library. Playback stops while connected.

## USB DAC

Settings → **USB DAC** (plug the cable in first). The computer or phone sees a "DAP Neo" sound card
(USB Audio Class 1, no driver needed) and its sound plays through the player, wired or over
Bluetooth, with the player's EQ. Formats: 16 or 24-bit at 44.1 or 48 kHz; pick one in the computer's
sound settings. The volume keys set the player's volume; hold OK for one second or unplug to finish.
About 20 ms of delay. The player's clock and the computer's differ slightly, so now and then one
sample is dropped or repeated to stay in step. Music on the card can't play while in this mode.

## Volume levelling (ReplayGain)

Settings → **Volume levelling**: Off, Track or Album. The player reads the `REPLAYGAIN_TRACK_GAIN`
and `REPLAYGAIN_ALBUM_GAIN` tags (FLAC and Ogg-style comments, ID3 `TXXX`, MP4 `----` atoms) and
scales each song by that many decibels before the EQ. Track mode uses the track value, Album mode the
album value; each falls back to the other when only one is present, and songs without tags play
unchanged. Boosts are capped at +3 dB, because the peak tags are not read and a larger boost could
clip; cuts go down to -24 dB.

## Headphone gain

Settings → **Headphone gain**: Low (the default) or High. High drives the headphone amplifier harder
for headphones that need more power; it takes effect at once, also during playback. Turn the volume
down before switching to High. The Neo has one headphone output, so there is no output setting.

## Diagnostics and stopwatch

Settings → **Diagnostics and stopwatch**. The stopwatch starts and stops with a tap on its top row
and resets with the row under it. Below it: uptime, battery voltage, name memory left, firmware
version and the state of the second-core decoder (ready, file missing, wrong version, stopped
answering), then the audio path: output format, decode load (time spent decoding as a share of the
audio played, with the share spent reading the card in brackets, and "core 1" when the second core
did the decoding), the CPU clock, the longest gap between service calls since the screen opened and
the part of the program that caused it, and buffer / FIFO dropouts.

## FLAC on the second core

With `kanofw.c1` on the card, the first core loads it at start-up into the end of core 1's RAM. For
each FLAC song it restarts core 1, which opens the file and decodes one block at a time into the
playback buffers while the first core keeps drawing the screen. Core 1 cannot reach the card, so it
asks for file data, 16 KB at a time, through the control block and the first core reads it straight into core 1's
input buffer. Core 1 runs at 100 MHz, half the first core's speed, which is enough for FLAC up to 48 kHz;
songs above 48 kHz are decoded on the first core. If core 1 stops answering for 2 s,
the first core reopens the file and carries on decoding itself. ALAC, AAC, MP3 and WAV stay on the
first core.

## Playlists

The **Playlist** tab lists every `.m3u` and `.m3u8` file on the card (up to 16, 512 songs each),
sorted by name; tap one to see and play its songs. Lines starting with `#` are skipped, and a UTF-8
byte order mark, Windows line endings and `\` separators are handled. Each line is looked up
relative to the playlist's folder (absolute `/...` paths and `D:\...` paths work too); if that fails,
the file name alone is tried in the playlist's folder, so lists made on a computer still work after
copying the album. Songs that can't be found are left out. Changing a playlist makes the next start
rescan.

## Up next

On Now Playing, the list icon in the top-right corner (one wheel click past Repeat) opens **Up
next**: the playing song first, then everything queued after it. Tap a song to play from there
(the songs before it are skipped), hold OK on a song to remove it from the queue, hold OK on the
playing song or double-press OK to go back. Holding OK on a song row anywhere else still adds it
to play next.

## Gapless playback

When a song ends, the next one is decoded straight into the same audio buffer, so albums play
through without a gap (FLAC and WAV exactly; MP3 keeps the encoder's own padding). If the next song
has a different sample rate, the buffer plays out first and the DAC restarts, which leaves a short
pause. Skipping or seeking fades the old sound out over about 15 ms instead of cutting it.

## Power

Settings → **Power**. Tap a row to step through its choices.

| Row | Choices | What it does |
|---|---|---|
| Screen off after | Never, 15 s, 30 s, 1 min (default), 2 min, 5 min | Turns the screen off after that long without a key press |
| Sleep timer | Off, 15, 30, 45, 60, 90 min | Saves and powers off when the time runs out; the row shows the minutes left. Not kept after power off |
| Turn off when idle | Never, 5, 10 (default), 30, 60 min | Powers off after that long with nothing playing, no key press and no USB power |
| Pause on unplug | On (default), Off | Pauses when the headphones are pulled out or the Bluetooth headphones disconnect, and plays again when the same output returns |

The battery is treated as empty below 3.45 V: after 3 s under that without USB power the player
shows "Battery low. Turning off.", saves and powers off.

## Saved library

Copy `out/sdcard/kanofw.lib` (512 KB, made by `build.py`) to the root of the SD card once. After the
first scan the firmware keeps the whole library in it (songs, albums, artists, genres and names), so
later starts load it instead of reading every song's tags. At each start the firmware walks the
folders and compares a fingerprint of every music file and folder cover (name, size, position on the
card, modified time) with the one in the file; any difference means a full scan and a new save.
Song titles are kept in this file, not in memory: the player reads the few it is showing (a dozen
are cached). That is what lets the library hold 5,000 songs with 64 KB of name memory. Without the
file every start scans, and titles share the 64 KB with the other names, so a large library is cut
short ("Library full: first N songs"). Only the sectors that already belong to the file are
written. The file is checked when read; a damaged or half-written one is ignored.

Settings → **Rescan SD card** reads the card again, ignoring the saved library, and writes a new
one. Use it when a change was not noticed, for example a song whose tags you edited without changing
its size or date. Playback stops, the screen shows "Loading music..." until the scan is done (a few
seconds for a small library, longer for thousands of songs), and the player opens on its start
screen with an empty queue; likes, presets and settings are kept.

## Saved settings

Copy `out/sdcard/kanofw.sav` (8 KB, made by `build.py`) to the root of the SD card once. The firmware
keeps the volume, shuffle, repeat, liked songs and albums (up to 898), the last 32 songs played
(the Recent list on Home) and the song and position to resume in it, plus the screen brightness and the power settings. Without the file nothing is saved. The firmware never creates files or changes the file
system: it only overwrites the 16 sectors that already belong to this file, alternating between
two copies and reading each write back. Songs are remembered by where their file starts on the
card, so re-copying a song forgets its like.

## License

GNU General Public License v3.0 or later. See `LICENSE`. Written from scratch; the Fosi and NeoPod projects were used only as references for hardware facts (register addresses, pins, init sequences). Fonts in `assets/fonts` keep their own licences.
