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

**1.0-beta** (build V236). Beta means: every feature below is built and passes the PC checks, but the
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
- The player never creates files: `kanofw.sav` and `kanofw.lib` must be copied to the card once (see [Install](#install)).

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
| VOL+ / VOL- | Volume |

On Home, OK on the category row moves to the next category, an OK double press returns to that row
first, and OK hold on it (with Albums or Artists shown) opens the letter picker: turn the wheel to a
letter, OK to jump, double press to cancel.

### Now Playing

| Key | Action |
|---|---|
| Wheel | Volume |
| OK tap | Play / pause |
| OK double press | Open the menu: Add to favorites, Shuffle, Repeat, Up next, the album's songs |
| OK hold | Close Now Playing |
| VOL+ tap | Previous song |
| VOL- tap | Next song |
| VOL+ hold | Rewind |
| VOL- hold | Fast-forward |

### Lock screen

Tapping Power turns the screen off; tapping it again shows the lock screen. With music queued it shows
the cover, title, artist and the seek bar. Unlocking takes 18 wheel clicks in either direction; a bar
shows the progress and resets after 2.5 s without scrolling. The keys are listed under
[Controls](#lock-screen-and-screen-off).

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
