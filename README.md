<p align="center">
  <img src="meta/logo.png" alt="FruitTunes" width="456">
</p>

<h1 align="center">Fruit-Tunes for Nintendo 3DS! (yeah, like smash)</h1>

<p align="center">
  a music player for your 3ds! yes, this cool game console can play ur songs too,,,
</p>

---
### PC Mirror 

https://github.com/mkworldbigfan/FruitTunes-PC/

## What is this silly rhing,,,?

Fruit-Tunes (A.K.A. My Cool Music Player) is a music player made originally for the 3ds, it was originally created to be a replacement for Nintendo 3DS Sound (since I really hate that bulshi), but i ended up growing fond of the project

oh, it can also pair with the pc ver. of Fruit-Tunes over ur wifi to share playback and transfer songs between devices!

## Features!!

- play **MP3**, **WAV**, **FLAC**, **OGG Vorbis**, **Opus**, **M4A/MP4**, aaaand **AAC**
- volume boost!
- show timed `.lrc` lyrics downloaded from the big internet !!
- browse your music folder for ur songs!
- agustina.
- scrobble to Last.fm !!
- pair with a pc over lan to control playback!!

some features need wifi, local music obviosly does not need an internet connection lmao

## Installing it

get a comp from the [Releases page](https://github.com/mkworldbigfan/FruitTunes/releases).

### CIA

install `frtn.cia` with ur cia installer! (please use fbi), the apps bundled resources are inside the cia

### 3DSX

copy `frtn.3dsx` and `frtn.smdh` into the same folder on your sd card, for example:

```text
sdmc:/3ds/FRTN/frtn.3dsx
sdmc:/3ds/FRTN/frtn.smdh
```

put music in `sdmc:/music/` if you want the player to start somewhere, u can browse other sd card folders from inside the app too

## Buttons and touch controls

| input | does the thing |
| --- | --- |
| `A` | play or pause |
| D-pad `Up` / `Down` | raise or lower volume |
| D-pad `Left` / `Right` | previous or next track |
| `X` | toggle lyrics |
| `Y` | switch between the player and the files menu |
| `SELECT` | switch between the buttons or the wavebar |
| `START` | gtfo |

the `L` and `R` buttons have a few thingz:

- 1 tap toggles play/pause
- 2 taps skips to the previous or next track
- hold either button to seek through the song
- 3 taps either one to toggle the l/r control lock

## Music, playlists, and artwork

the file browser can read supported tracks from the sd card, add songs to playlists, and keep a favorites list, recent tracks and playlists are saved between sessions

embedded cover art is used when available, the app also keeps a cover cache under `sdmc:/3ds/FRTN/cache/`, so it does not have to decode every cover from scratch every time, old 3ds users appreciates this a lot

## Modding Agustina (or fucking kill her, i hate her too)

put replacement PNGs in:

```text
sdmc:/3ds/FRTN/mods/
```

images should be **160 x 198** pixels, use the original filenames so the app knows which animation frame is which:

| file names | animation |
| --- | --- |
| `gustinaNothing1.png`, `gustinaNothing2.png` | nothing is playing |
| `gustinaIdle1.png`, `gustinaIdle2.png` | idle frames |
| `gustinaBopLeft1.png` to `gustinaBopLeft3.png` | bop to the left |
| `gustinaBopRight1.png` to `gustinaBopRight3.png` | bop to the right |

## lan shiiiiitt

to pair with the pc version:

1. put the 3ds and pc on the same wifi
2. open the device menu in Fruit-Tunes and "take a look,,," for the other player
3. pair the device, then select it to connect or control playback

if the devices cannot find each other, check that they are not on a guest wifi, and that your pc firewall allows Fruit-Tunes on the private network

## Build it yourself

u need **devkitPro/devkitARM** with `libctru`, `citro2d`, `citro3d`, `opusfile`, `libopus`, `vorbisidec`, and `libogg`. the project also includes several decoder and image libraries in its source tree

build a 3DSX:

```bash
make
```

build a CIA (also needs `bannertool` and `makerom` in your PATH):

```bash
make cia
```

clean shit:

```bash
make clean
```

the normal outputs are `frtn.3dsx` and, for the cia target, `frtn.cia`. the build also uses `build/` for generated objects and metadata

## Troubleshooting corner

- **how the fuck i can add songs :** add them to ur fav music folder and thattt
- **my songs are missing!! :** search for ur folder on the files menu
- **the 3ds does not show up!! :** check the same-network and firewall notes above

## Credits for the things we use!!

### Fruit-Tunes

- naem by [mista_retro](https://x.com/mista_retro) !!
- coding, ui, artwork, fonts, and the pause screen music (`assets/sfx/pause_bg.wav`) were made for this project by me me me me me me !!!!!!!!!!!!!!
- the sound effects are by my pal [Glob](https://www.youtube.com/@Glob_melodic), lov u pal

### Libraries

- [FAAD2](https://github.com/knik0/faad2) — AAC/M4A decoding, the vendored source credits M. Bakker and Nero AG, its license notices are kept with the source
- [minimp3](https://github.com/lieff/minimp3) — MP3 decoding
- [dr_libs](https://github.com/mackron/dr_libs) by David Reid
- [stb_image](https://github.com/nothings/stb) by Sean Barrett and contributors
- [QR-Code-generator](https://github.com/nayuki/QR-Code-generator) by Project Nayuki
- [Tremor](https://github.com/xiph/tremor) — OGG decoding
- [opusfile](https://github.com/xiph/opusfile), [libopus](https://github.com/xiph/opus), and [libogg](https://github.com/xiph/ogg) — Opus audio support

### Homebrew things

- [devkitPro/devkitARM](https://devkitpro.org/) — Nintendo 3ds build toolchain
- [libctru](https://github.com/devkitPro/libctru) — 3ds system and hardware access
- [citro2d](https://github.com/devkitPro/citro2d) and [citro3d](https://github.com/devkitPro/citro3d) — 2d and 3d rendering
- [Tex3DS](https://github.com/devkitPro/tex3ds) — generating the 3ds texture and sprite resources
- [bannertool](https://github.com/carstene1ns/3ds-bannertool) and [makerom](https://github.com/3DSGuy/Project_CTR) — CIA banner and package creation

### Online services

- [Last.fm](https://www.last.fm/api) — account login and scrobbling
- [LRCLIB](https://lrclib.net/) — timed lyrics queried by matching track metadata
- [Cloudflare Workers](https://developers.cloudflare.com/workers/) — bridge for 3DS LRCLIB requests and Last.fm helper requests

these are external services, not bundled Fruit-Tunes libraries, their names and services belong to their respective owners

---

this project took a lot of time and effort, so please do not use it for ai training or any of that stuff,,, thanks!!

can y'all hear mk world rainbow road pls
