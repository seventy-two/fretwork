# Shredline

*Called Fretwork until 1.1.0; settings from then carry over.*

An all-in-one music reader for learning songs. It opens Guitar Pro tabs
(`.gp`, `.gpx`, `.gp5`, `.gp4`, `.gp3`), MIDI files (`.mid`, `.midi`)
and Rocksmith custom songs (`.psarc`), and shows each part the way it's
easiest to learn from: tab, standard notation or both, for one track or
several at once; a highway for guitar and bass; notes falling onto a
keyboard for piano, or onto a kit for drums; a vocal part's notes and
lyrics to sing along with. It plays along with a
General MIDI soundfont (or a Rocksmith song's own recording) at any
speed, with loops, in dark, light and OLED themes. Small fixes (a wrong
fret, a note on the wrong string, a rhythm that doesn't add up) can be
made in place and saved as a Guitar Pro 7 `.gp` file. For Windows and
Linux, or in the browser at https://shredline.0x48.io.

It also opens Rocksmith 2014 custom songs (`.psarc` with arrangement XML,
as custom song tools make them; the game's own songs only have binary
charts, which it can't read yet). Each guitar and bass part becomes a
track, timed beat by beat to the song, and the song's own recording plays
along: in the mixer it has its own strip, and the tracks start muted so
you can unmute or solo the part you're learning. Slowed down, the
recording keeps its pitch.

Any tab can play along with a recording of the song too: add an MP3, WAV,
FLAC or Ogg file from the mixer, or drop it on the window. To line the two
up, tap the first beat of each bar as the recording plays (a few bars do
for a steady band; tap on through where it speeds up or slows down), and
nudge by ear against the metronome. The tab's timing is then stretched to
fit the recording, so the score and highway follow the band, and slowing
down, looping and the rest work as they do with the tab alone.

It's not a tab editor: there's no adding tracks, no bar or score set-up.

![Dark](docs/dark.png)

| Light | OLED, with a loop selected |
| --- | --- |
| ![Light](docs/light.png) | ![OLED](docs/oled.png) |

The highway (H), in its three styles (Shift+H):

| Lanes | Fretboard |
| --- | --- |
| ![Highway: lanes](docs/highway-lanes.png) | ![Highway: fretboard](docs/highway-fretboard.png) |

| Scroll |
| --- |
| ![Highway: scroll](docs/highway-scroll.png) |

The screenshots show `tools/demo.cpp`'s made-up song.

## Download

From [Releases](https://github.com/seventy-two/shredline/releases):

- **Windows**: `shredline-<version>-setup.exe` installs it for you (no
  administrator needed): Start Menu, opening Guitar Pro files, and an
  entry in Installed apps to remove it. Or `-windows.zip`, the exe alone.
  Neither is signed, so SmartScreen may ask first ("More info", "Run
  anyway").
- **Linux** (x86-64, glibc 2.38 or newer: Ubuntu 24.04, Debian 13,
  Fedora 39 and later): unpack `-linux-x86_64.tar.gz` and run
  `./shredline`; SDL3 comes with it.

Or, nothing to install: **[shredline.0x48.io](https://shredline.0x48.io)**
runs it in the browser (any desktop browser with WebGL 2). Open a tab
with the Open button or drop one on the page; it's kept in the browser
for next time, with your settings. Saving downloads the `.gp`.

`tools/release.sh` makes the downloads; `make web` (with Emscripten's
`emsdk_env.sh` sourced) makes the browser build in `build/web`.

## What it does

- **Views**: pages or one long line; per track, notation, tab or both;
  several tracks stacked with their bars lined up. Time and key
  signatures, tempo marks and changes, sections, repeats with their
  counts, first and second endings, segno, coda, D.C. and D.S. signs,
  bar numbers, chord names, lyrics and the usual techniques (bends,
  slides, hammer-ons, vibrato, palm muting, harmonics and so on).
- **Highway** (H): a track's notes coming towards you, with the fret on
  each note, sustains, chords, techniques and bar lines. Three styles
  (Shift+H): a lane per string, as in Guitar Hero; the fretboard, as in
  Rocksmith, seen from above the neck: the strings across the front (the
  lowest at the top) with the fret numbers under them, each note coming
  down its fret's lane to land on its string, and the neck following
  your hand; or a tab staff scrolling in from the right to a still play
  line, as in a classic rhythm game. Made for fast playing:
  notes that aren't picked (hammer-ons, pull-offs, slides, taps) are
  narrower and wired to the note before, a note or chord struck again is
  left plain so the changes stand out, each move of the fretting hand is
  marked, and thick runs are spread out. A palm-muted stretch runs in a
  darker channel between two rails in its string's colour, with no shine
  and no ringing tail, so chugs and the open notes between them can be
  told apart at a glance. A loop comes round again at its
  end; the wheel moves a beat. View (top right) sets how far ahead it
  shows (Ctrl+wheel), the scroll's speed, the perspective and which way
  round the strings go; an eight-string split over two seven-string
  tracks, as Guitar Pro 5 files have to, is joined into one. Its track
  is picked top left (Tab steps through them), and Notes (N) writes each
  note's name in place of its fret.
- **Piano** (on the highway, for a piano, organ or synth part): the notes
  fall onto a keyboard, as in Synthesia, each in its key's column and as
  long as it's held; the right hand green, the left blue; keys light as
  they sound. Chords are joined along their leading edge and soft notes
  are a little dimmer. View has "Inverse key colours" for a dark
  keyboard: dark naturals, light sharps.
- **Drums** (on the highway, for a drum part): the kit seen from the
  drummer's seat, only the pieces the part plays (from a three-piece to
  a double-kick kit with every tom and cymbal), each with a lane above it
  for its notes to fall down; the kick as a bar right across. Drums dip
  and cymbals rock as they're struck; open and closed hi-hat, ghost
  notes, accents, flams and rolls each look their own. A left-handed kit
  a split double kick (each foot on its own half) and the kit's width are in View.
- **Sing** (on the highway, for a vocal part: one named for a voice, on a
  voice instrument, or carrying the lyrics): the notes scroll past a line
  as bars at their pitch, as in SingStar, with each syllable under its
  note and the lyrics along the bottom a line at a time, filling in as
  they're sung, the next line underneath, each coming up two bars before
  it's sung. Tabs that write the words as text over the notes show those
  lines instead.
- **Lyrics found online**: a tab with a vocal track but no words gets them
  from [LRCLIB](https://lrclib.net) when it opens, split into syllables
  and spread over the vocal notes, a line to each phrase. The Sing view's
  Lyrics button searches by artist and song to pick other lyrics, or to
  put the tab's own back. Only the artist and song name are sent, to
  Shredline's own search (`server/lyrics`), which asks LRCLIB.
- **Colours**: each highway's View list has presets (Distinct, Fancy and
  Subtle) and a swatch per string, hand or drum, to pick its colour;
  "Default colours" puts them back.
- **Playing**: follows repeats, endings and jumps; per-track volume, pan,
  mute and solo; speed (with an optional ramp that speeds up each time
  round a loop), transposition, metronome and count-in. Drag across the
  score to select beats or bars and loop them. Palm mutes and dead notes
  sound muffled, and a clean guitar's harmonics bell-like.
- **Instruments** (Settings): GeneralUser GS, the default, or FluidR3,
  each downloaded from shredline.0x48.io the first time and kept; or
  Sonivox, small and built in, which plays until the one chosen is ready.
- **Loops**, in any view, from the strip under the toolbar (the whole
  song, bar by bar): Shift+drag across bars to loop them, double-click a
  section to loop it, drag a loop's end to make it longer or shorter. A
  song keeps as many loops as you like, each by name ("Solo", "Bridge
  riff"; to start with, the section it covers): the arrow beside the loop
  button, or a right click on the strip, lists them to pick, name and
  drop, and 1 to 9 go straight to one. The same list sets a rest between
  rounds, in beats or bars, to reset your hands: the next round's notes
  come up through it, and the count-in or the metronome counts it if
  either is on.
- **Sound delay**: Bluetooth headphones and some speakers play a moment
  late, and the notes would reach the line before you hear them. Settings
  (Ctrl+,) has a delay to hold the drawing back by (or bring it forward),
  and a test to set it by ear: a click plays, and you tap along to it, or
  move the slider until a bouncing ball lands as each click sounds.
- **Full screen**: F11, or the button beside the window's own; Esc or F11
  leaves it. In the browser too.
- **Library**: Ctrl+O searches your tabs by artist and song as you type.
  To begin with it looks in `Documents\guitar` and `Downloads` on Windows,
  and in `~/Documents/guitar` and `~/Downloads` on Linux (or the folders
  in `SHREDLINE_LIBRARY`, separated by colons), a few folders deep;
  Settings adds and removes folders. Browse opens a file from anywhere,
  as does dropping one on the window.
- **Fixes**: press E to edit. Arrows move the caret, digits set frets,
  **Alt+Up/Down moves a note to the next string at the same pitch**, and
  there are keys for durations, dots, triplets, inserting and deleting
  beats and the common techniques. Bars that don't add up are marked.
  Undo and redo; Ctrl+S saves.
- **Saving**: always a Guitar Pro 7 `.gp`. A `.gp` is saved in place (the
  first save keeps a `.gp.bak` of the original); a `.gpx`, `.gp5`, `.gp4`
  or `.gp3` is saved next to it as `<name>.gp` and the original is left
  alone. For `.gp` and `.gpx` files only the edited notes are rewritten,
  so everything else in the file is kept as it was.
- Remembers each file's tracks, view, mixer, loops and speed, and the
  window's place, in `state.json`: in `%APPDATA%\shredline` on Windows,
  `~/.config/shredline` on Linux, and the browser's own storage on the
  web.

## Keys

F1 in the app shows them all.

| Key | |
| --- | --- |
| Space | play / pause |
| Home | back to the start (of the selection) |
| Drag, Shift+click | select beats and bars to loop |
| Ctrl+L, F9 | loop on / off |
| Shift+drag on the strip | loop those bars |
| Double-click on the strip | loop that section |
| Drag a loop's end on the strip | make it longer or shorter |
| Right-click on the strip | the loops kept, and a rest between rounds |
| 1-9 | go to a kept loop |
| Esc | drop the selection |
| M, C | metronome, count-in |
| V | pages / one long line |
| H, Shift+H | highway; its style (lanes / fretboard / scroll) |
| Ctrl+G | go to a bar |
| [ ] | slower / faster |
| Alt+Left / Right | move the loop back / on by its length |
| Ctrl+wheel, Ctrl+= / - | zoom |
| Ctrl+T | theme: dark, OLED, light |
| F11 | full screen (Esc leaves it) |
| Ctrl+, | settings: sound delay, library folders |
| E | edit on / off |
| Alt+Up / Down | (editing) move the note a string up / down, same pitch |
| 0-9, Del | (editing) fret, delete the note |
| Num + / - | (editing) shorter / longer |
| H S B V P X O I L ; | (editing) hammer-on, slide, bend, vibrato, palm mute, dead, ghost, let ring, tie, accent |
| Ctrl+Z, Ctrl+Y, Ctrl+S | undo, redo, save |

## Command line

```
shredline.exe [--bar N] [--loop A-B] [--track T] [file]
```

opens a file at bar N, looping bars A to B, showing track T (all
counted from 1). A second start passes its file to the window that's
already open.

## Building

Windows, with Visual Studio 2022 (or its Build Tools) and the C++ workload:
run `build.bat`. It builds and runs the tests, then `build\shredline.exe`
(Win32, Direct3D 11 and Dear ImGui; the small Sonivox soundfont is built
in, and the others are downloaded when chosen).

Linux (for tests and screenshots: SDL3 and OpenGL): `make`, `make test`.
The Linux build takes `--mute` and `--script file` to drive it under Xvfb;
`tools/shoot.sh` does that and saves PNGs. The tests make their own Wwise
audio; `SHREDLINE_TEST_WEM=song.wem make test` decodes a real file as well.

Tools (`make tools`): `dump` prints a score as text; `tools/ref` compares
that with [alphaTab](https://github.com/CoderLine/alphaTab)'s reading of
the same files (`npm install` there first); `resave` and
`tools/roundtrip.sh` check saving; `render` writes a song to WAV;
`wem2wav` decodes Wwise Vorbis audio (a Rocksmith 2014 song's `.wem`) to
WAV; `midicheck` reads MIDI files and reports how far playback is from
the files' own note times; `demo` writes the demo song. `tools/icon.py` (Python with Pillow)
draws the icon, `src/app.ico`.

## Credits

- The Guitar Pro readers follow [alphaTab](https://github.com/CoderLine/alphaTab)'s (MPL 2.0).
- [Dear ImGui](https://github.com/ocornut/imgui), [miniaudio](https://miniaud.io),
  [TinySoundFont](https://github.com/schellingb/TinySoundFont),
  [miniz](https://github.com/richgel999/miniz), [pugixml](https://pugixml.org),
  [stb_vorbis](https://github.com/nothings/stb) and
  [nlohmann/json](https://github.com/nlohmann/json) (MIT/zlib/public domain;
  see `third_party`).
- [Bravura](https://github.com/steinbergmedia/bravura) music font (SIL OFL 1.1,
  `res/bravura-OFL.txt`).
- [Chakra Petch](https://github.com/m4rc1e/Chakra-Petch) Bold for the
  highway's fret numbers (SIL OFL 1.1, `res/chakrapetch-OFL.txt`). It isn't
  in the repo: `make` and `build.bat` fetch it from a fixed Google Fonts
  commit into `build/fonts` and check its checksum.
- Wwise Vorbis audio (`src/wem.cpp`) is rebuilt as Ogg Vorbis the way
  [ww2ogg](https://github.com/hcs64/ww2ogg) by Adam Gashlin does it, with
  ww2ogg's codebook library `packed_codebooks_aoTuV_603.bin` (BSD 3-clause,
  `res/ww2ogg-COPYING`); [vgmstream](https://github.com/vgmstream/vgmstream)
  documents the header. The library isn't in the repo either: the builds
  fetch it from a fixed ww2ogg commit into `build/wwise` and check it.
- Sonivox General MIDI soundfont (Apache 2.0, `res/sonivox-LICENSE`).
- [GeneralUser GS](https://schristiancollins.com/generaluser.php) by
  S. Christian Collins (its own licence, free to use in software),
  and FluidR3 GM by Frank Wen (MIT), downloaded when chosen, not in the
  repository; TinySoundFont is changed to muffle muted notes
  (`tsf_channel_set_filtercap`).
