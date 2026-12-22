# Megpoid the Music# Recomp

Static recompilation of *Megpoid the Music#* (PSP, ULJM06226) for macOS on Apple silicon, in the
manner of [ProjectDivaRecomp](https://github.com/Rhalekey/ProjectDivaRecomp) and on the same
toolkit, [psprecomp](https://github.com/Rhalekey/psprecomp). The game's 9,942 functions are turned
into C and compiled to a native program; the PSP's firmware, graphics and sound are replaced by a
host written for it.

You need your own copy of the game. Nothing from it is in this repository.

## State

| Part | State |
|---|---|
| Opening movie, title, menus | Work |
| Rhythm game | Plays, with character, stage, notes, lyrics, score and results. One song played to the end and cleared |
| GUMI Room, My Data | Open and draw |
| Saving and loading | Work; saves are kept in `data/ms` |
| Tutorial | Starts; not played through |
| Shop, gallery, wardrobe, options | Open and draw |
| Diary entries, playlists in the PV player | Not tried: a new save has none |
| Ad hoc play, downloaded songs, data install | Not supported. Install would also leave mods out |
| Graphics | Drawn by Metal as sharp as the window is large, with menu text and buttons redrawn in high definition, at the display's refresh rate |
| Controllers | Xbox, PlayStation and Nintendo, and the keyboard. The game shows the buttons of the one in use |
| Discord | Shows the menu or song, how far it is and the score. Needs an application ID of your own, see below |
| Mods | Textures, models and songs |
| Sound | Music and effects, with every feature of the PSP's sound chip, reverb and noise included |
| Language | Japanese and English, switched while playing |

## Building

1. macOS 14 or later, the Xcode command line tools, Python 3, and `brew install sdl3 ffmpeg`.
   CMake and Ninja are fetched into `build/venv` if you have none.
2. The toolkit:

       git submodule update --init

3. The disc. Copy what the image holds into `build/disc`:

       hdiutil attach -readonly -nobrowse -mountpoint /tmp/megpoid megpoid.iso
       mkdir -p build/disc && cp -R /tmp/megpoid/ build/disc/ && chmod -R u+w build/disc
       hdiutil detach /tmp/megpoid

4. The game's program, `PSP_GAME/SYSDIR/EBOOT.BIN`, is encrypted (`BOOT.BIN` is blank). Decrypt
   your copy with a tool such as [pspdecrypt](https://github.com/John-K/pspdecrypt) and save the
   result as `build/game/EBOOT.elf`.
5. Recompile and build, which takes about a minute:

       tools/build.sh build/game/EBOOT.elf

6. Play:

       tools/run.sh

## Controls

| PSP | Keyboard | Xbox | PlayStation | Nintendo |
|---|---|---|---|---|
| D-pad | Arrows | D-pad | D-pad | D-pad |
| Analog stick | none | Left stick | Left stick | Left stick |
| Circle (confirm) | X | B | Circle | A |
| Cross (back) | Z | A | Cross | B |
| Square, Triangle | A, S | X, Y | Square, Triangle | Y, X |
| L, R | Q, W | LB, RB | L1, R1 | L, R |
| Start, Select | Return, Backspace | Menu, View | Options, Share | +, - |
| **Settings menu** | Esc | Press the right stick | Press R3 | Press the right stick |

F2 switches the language, F11 the full screen. Every button in the table except the analog stick can be
changed in the settings menu, under Controls. Other makes of controller are shown as Xbox.

## Settings menu

Esc or a press of the right stick opens it anywhere; a song that is playing is paused. It works with the
keyboard, a controller or the mouse, and everything is kept in `data/settings.ini`.

- **Graphics**: resolution, supersampling, edge smoothing, texture filter, frame rate, smooth motion,
  vertical sync, high-definition or original text and buttons, picture shape, full screen, frame counter.
- **Controls**: the buttons of the keyboard and of controllers.
- **General**: language, which buttons are shown, Discord status, quit.
- **Mods**: each mod on or off, saving the game's textures.

The game itself runs at 60 frames a second at most. On a faster display, "Smooth motion" draws the frames
in between, from where things were and where they are now. That shows the game one frame later; turn it
off if you want the shortest delay.

## Discord

Discord shows a status under the name of an application, and this project has none. To use it:

1. Make an application at <https://discord.com/developers/applications>. Its name is what your friends
   see after "Playing".
2. Copy its Application ID into `data/settings.ini`, as `discord_client_id=<the ID>`, while the game is
   closed.

The Discord app must run on the same computer. General in the settings menu says whether it is connected,
and turns it off.

## English

F2, or the settings menu, switches between Japanese and English at any time; what is on screen changes
at once.

English covers menus, messages, items, conversation, the diary, song names and the labels that are
pictures. These stay Japanese: song lyrics, the staff roll, voices, and names you typed yourself.
With `MEGPOID_RENDERER=software` the picture labels stay Japanese too.

The translations are in `src/text/english.tsv` (text) and `src/text/pictures.tsv` (pictures). The
Japanese is not in them, only a hash of it. To change or add one:

1. Play with `MEGPOID_TEXT_LOG=<file>`, which collects the strings that have no translation.
2. Write the pairs to a file outside the repository and run `tools/add_english.py <file>`; its
   first lines describe the format.
3. Build again.

## Mods

A mod is a folder in `data/mods`. The settings menu lists them and opens the folder. New mods, and changes
to files and songs, need a restart. The first start after a change takes a little longer.

    data/mods/My Mod/
        mod.ini                                    name, author, about (optional)
        textures/<file of the game>.png            pictures in place of the game's
        files/<file of the game>                   any other file, such as models
        songs/<any name>/song.ini                  new songs

`mod.ini` and `song.ini` hold lines of `key = value`, in UTF-8. If two mods change the same thing, the one
later in the alphabet wins.

The game's files are in `build/disc/PSP_GAME/USRDIR/DATA.ZIP`, which any unzip program opens. Do not put
files of the game itself into a mod you share.

### Textures

There are two ways to name one; the picture can be larger than the original, of the same shape:

- By file: `textures/UI/PSP/BANNER002.png` stands in for the game's `UI/PSP/BANNER002` whatever its ending.
- By content: turn on "Save the game's textures" under Mods and play. Each texture shown is written to
  `data/textures`. Edit one and put it into `textures` under the name it has.

### Models

`tools/model.py` turns a model into glTF, for Blender and others, and back:

    unzip build/disc/PSP_GAME/USRDIR/DATA.ZIP 'OBJECTS/OBJ_MIGU_A11/*' -d /tmp/game
    tools/model.py export /tmp/game/OBJECTS/OBJ_MIGU_A11/OBJ_MIG.BMD gumi.glb
    tools/model.py import /tmp/game/OBJECTS/OBJ_MIGU_A11/OBJ_MIG.BMD gumi.glb \
        "data/mods/My Mod/files/OBJECTS/OBJ_MIGU_A11/OBJ_MIG.BMD"

`OBJ_MIGU_A11` is the outfit a new game starts with. The shape, the weights and the faces (shape keys) are
taken from the glTF file. The bones and materials stay the game's, as its dances go by them, so keep the
number at the start of their names. The model's textures are replaced as above. The game has the PSP's
memory: a model far heavier than the original may not load.

### Songs

A song needs a title and a sound file of at least 5 seconds. All of `song.ini`:

| Key | Meaning |
|---|---|
| `title`, `artist` | As shown |
| `audio` | The sound, in any format ffmpeg reads. `song.mp3` if not given |
| `start`, `length` | Which part of it to play, in seconds. The whole if not given |
| `chart` | The notes: `chart.mid` if not given, or a `.txt` |
| `tempo` | Beats a minute, for a `.txt` chart that counts in beats |
| `offset` | Moves the notes later, in milliseconds; negative is earlier |
| `lyrics` | `lyrics.txt` if there is one: lines of `<seconds> <words>`; a line without words clears them |
| `easy`, `normal`, `challenge`, `expert` | The stars of each difficulty |
| `dance` | The dance and stage of one of the game's songs, `S001` to `S030` |
| `picture` | The cover. One is drawn if there is none |
| `preview` | Where the preview in the list starts, in seconds |
| `lyricist`, `composer`, `arranger`, `dancer` | The credits |
| `number` | Its number in the saved game, from 101. Made from the folder's name if not given, so keep that name once people have records |

A chart as text:

    [easy]
    5 circle
    6.5 right
    8-10 circle            # held
    [normal]
    5 circle+up

Times are seconds, or beats after a line `beats`. As MIDI, each difficulty is a track named `easy`,
`normal`, `challenge` or `expert`; the tempo and lyrics of the file are used too.

| Button | Pitch | From |
|---|---|---|
| right, circle | 73, 77 | easy |
| up, triangle | 84, 88 | normal |
| left, square | 63, 67 | challenge |
| down, cross | 50, 54 | expert |

A note on a button its difficulty does not have yet is moved to one it has. A missing difficulty is copied
from the nearest one. Problems with a song are written to the terminal.

Limits: 150 songs from mods. The game's dances last about 90 seconds; in a longer song the dancer holds the
last pose. When a mod is off, your records for its songs are kept in `data/mod_songs.sav` and come back
with it.

## For testing

Environment variables, all optional:

| Variable | Effect |
|---|---|
| `MEGPOID_SET="msaa=0 fps=0"` | Settings for one run, by their names in `settings.ini` |
| `MEGPOID_RENDERER=software` | The CPU renderer, at 480x272 |
| `MEGPOID_LANG=en` or `ja` | The language to start in |
| `MEGPOID_REVERB=hall` | Adds reverb to the sound effects: `room`, `studio-small`, `studio-medium`, `studio-large`, `hall`, `space`, `echo`, `delay` or `pipe` |

The game itself never turns reverb or noise on, so without `MEGPOID_REVERB` it sounds as it does on a
PSP.

## How it works

`tools/build.sh` runs these in order:

- `tools/prepare_elf.py` relocates the program to its address in memory.
- psprecomp's `allegrexrecomp` turns it into C.
- `tools/fix_generated.py` corrects vector branches and float conversions that the recompiler gets
  wrong, and stops the build if it finds one it does not know.
- The C is compiled with psprecomp's runtime and the host in `src/host`.

psprecomp itself is not modified. Where it falls short for this game, the host replaces a firmware
call (`firmware.c`, `atrac.c`, `screen.c`), the sound mixer (`sas.c`) or the renderer (`render_metal.m`,
`render_soft.c`), or makes a thread that never waits give way (`preempt.c`). `CMakeLists.txt`
lengthens its movie queue.

For English, `tools/fix_generated.py` puts a hook in the game's five text routines, and `text.c` draws
the translation there with the game's own font, squeezed or wrapped to fit.

The menu text and buttons are redrawn while the game runs (`art.m`), with the M PLUS Rounded 1c font in
`assets/fonts`; none of the game's own pictures are in this repository. `input.c` knows the controllers,
`menu.m` draws the settings menu, `mods.c` and `song.m` put mods together with the game's archives in
`data/cache`, and `discord.c` talks to Discord.

`tools/decompile.sh` prints Ghidra's decompilation of chosen functions (`brew install ghidra`).

## Testing

    tests/smoke.sh        recompiles, builds and runs a small made-up program; needs no game files
    tests/host.sh         controllers, remapping, data files, archives, and all models through glTF and back
    tests/sas.sh          checks the sound mixer: samples, pitch, envelopes, noise, reverb

The game can be played by script, with no window, for a number of seconds:

    HIDDEN=1 MEGPOID_DATA=/tmp/t MEGPOID_SHOTS=2 MEGPOID_KEYS="4:start 7:start 9:start" tools/run.sh 20

`MEGPOID_KEYS` holds `time:button` or `from-to:button+button`; `language` switches the
language and `menu` opens the settings menu. `MEGPOID_SHOTS` saves a picture every
so many seconds under `MEGPOID_DATA`. The report at the end counts bad memory accesses, missing
functions and firmware calls that are not implemented; all three should be 0.

## No game files here

Neither the game nor the C generated from it may be committed or shared. Both stay in `build/` and
`data/`, which git ignores.
