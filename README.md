<p align="center"><img src="src/art/logo.svg" alt="Megpoid the Music#" width="560"></p>

# Megpoid the Music# Recomp

*Megpoid the Music#* (PSP, ULJM06226) as a native program for macOS, Windows, Linux, Android, iOS, the
Nintendo 3DS and the PlayStation 2. In English or Japanese, in high definition, at 60 frames a second or more, with
online play for four.

![Ten-Faced on Expert](docs/images/expert.webp)

You need your own copy of the game: the program asks for your disc image when it first starts. None of the game's files or code are
in this repository or in the installers. See [Installing](#installing).

This is a static recompilation. The game's 9,942 functions are turned into C and compiled to a
native program; the PSP's firmware, graphics and sound are replaced by a host written for it.

If you want to make a HD texture pack, new models, different translations, or other additions to this, please submit PRs or feedback!

**Contents:** [Features](#features) · [Systems](#systems) · [Installing](#installing) · [State](#state) ·
[Building](#building) · [Controls](#controls) · [Playing online](#playing-online) · [Online ranking](#online-ranking) ·
[Settings](#settings) · [English](#english) · [Discord](#discord) · [Mods](#mods) · [For testing](#for-testing) ·
[How it works](#how-it-works) · [Testing](#testing)

## Features

### Sharp at any size, 60 frames a second and up

Everything is drawn at the size of the window, with menu text and buttons redrawn in high definition. The first setting is a
steady 60 frames a second; 30 as on the PSP, and up to 240 if the display has it. The timing of the notes is the same at all
of them. More under [Frame rate](#frame-rate).

![Love Will Surely Soar☆ on Challenge](docs/images/challenge.webp)

![The results of a song played without a miss](docs/images/result.webp)

| PSP resolution, 480x272 | This version |
|---|---|
| ![The song list at the PSP's resolution](docs/images/songs-psp.webp) | ![The song list in high definition](docs/images/songs.webp) |

### VS for up to four players

Everybody plays the same song over the internet or on one network, and sees what the others hit and miss. One player opens a room and sends its code; there is
no account. The game's own co-op works online too. More under [Playing online](#playing-online).

![Four players in VS](docs/images/vs.webp)

| Voting for the next song | The result |
|---|---|
| ![The room of a VS game](docs/images/vs-room.webp) | ![The result of a VS game](docs/images/vs-result.webp) |

### English and Japanese

Menus, messages, items, conversation and the diary are translated, and F2 switches the language at any time. Song lyrics can be shown in Japanese or romaji,
or in English if you add them, and what GUMI says has subtitles. More under [English](#english).

| English | Japanese |
|---|---|
| ![The main menu in English](docs/images/menu-en.webp) | ![The main menu in Japanese](docs/images/menu-ja.webp) |

### GUMI's Room

Talk to GUMI, give presents, change outfits and furnish the room.

![Placing a double bass in GUMI's Room](docs/images/room.webp)

| Things to say | GUMI's answer, with a subtitle |
|---|---|
| ![Choosing what to say to GUMI](docs/images/talk.webp) | ![GUMI answers: Not bad, I guess.](docs/images/gumi.webp) |

### Keyboard, controllers and touch

Every button can be changed. The game shows the buttons of what you play with: Xbox, PlayStation, Nintendo or the keyboard. Phones and tablets have
buttons on the screen. More under [Controls](#controls).

| Controls in Settings | Buttons on a touch screen |
|---|---|
| ![The Controls page of Settings](docs/images/controls.webp) | ![A song with buttons on the screen](docs/images/touch.webp) |

### Graphics settings

Resolution, supersampling, anti-aliasing, texture filtering, frame rate and more, or "Auto-detect settings", which tries out
what the device can do. More under [Settings](#settings).

![The Graphics page of Settings](docs/images/graphics.webp)

### Nintendo 3DS and PlayStation 2

Versions for the original and the New 3DS and for the PS2 can be built from your disc. The 3DS's lower screen has touch menus, song cards
and pads to play on.

| Choosing a song on the 3DS | Playing |
|---|---|
| ![Both screens of the 3DS with the list of songs](docs/images/3ds-songs.webp) | ![Both screens of the 3DS during a song](docs/images/3ds.webp) |

### And also

- **[Online ranking](#online-ranking)** of everybody's best scores, for those who want to send theirs.
- **[Mods](#mods)**: your own songs, textures and models.
- **[Discord](#discord)**: your status shows the song and the score.
- **Unlock everything**, a switch in [Settings](#settings) that leaves your saved game as it is.

## Systems

| System | Processors | Graphics | Tested on |
|---|---|---|---|
| macOS 14 or later | Apple silicon, Intel (an app for each) | Metal | A Mac with Apple silicon; the Intel app through Rosetta |
| Windows 10 or later | x64, x86, arm64 | Direct3D 11 | Windows 11 for ARM in a virtual machine |
| Linux | x64, x86, arm64 | Vulkan | Ubuntu 24.04 in a virtual machine, with a software Vulkan driver; x86 only in part, through qemu |
| Android 8 or later | arm64 | Vulkan | The emulator |
| iOS and iPadOS 17 or later | arm64 | Metal | Xcode's simulator, as an iPhone and an iPad; not yet on a device |
| Nintendo 3DS with homebrew | original and New | PICA200 | An original 3DS XL and a New 3DS XL, and the emulator Azahar |
| PlayStation 2 with homebrew | | GS and VU1 | A PlayStation 2, and the emulators Play! and PCSX2 |

The first five are the same program, and all that follows is about them. The 3DS and PS2 versions are the
game in English or Japanese, without the online play, mods and menus added here. They start in the console's own language,
Japanese or else English, and change it at once: with L + R + SELECT, or on the 3DS with the lower screen's button. There the lower
screen has touch menus, song cards and pads to play on, and a New 3DS shows the scenes in 3D. `platform/3ds/README.txt` and
`platform/ps2/README.txt` tell how to install them.

## Installing

`tools/installer.sh` makes an installer for each system, into `dist/installers`. They hold nothing of the game, so they are what
to give to others; everyone brings their own disc image.

| System | File | How |
|---|---|---|
| macOS | `...-mac-arm64.dmg` (Apple silicon), `...-mac-x64.dmg` (Intel) | Drag the app to Applications. At the first start, allow it in System Settings, Privacy & Security: it is not signed with an Apple developer's name |
| Windows | `...-windows-x64-setup.exe`, `-x86`, `-arm64` | Open it. No administrator is needed. It is not signed, so SmartScreen may ask: More info, Run anyway |
| Linux | `...-linux-x64.run`, `-arm64`, `-x86` | `sh <file>`. It installs for you alone, in `~/.local/share/megpoid-the-music`, with a menu entry and `uninstall.sh` |
| Android | `...-android-arm64.apk` | Open it on the device and allow it to be installed |
| iPhone, iPad | `...-ios-arm64.ipa` | It has to be signed as it is installed, see "iPhone and iPad" below |

At its first start the program asks for the disc image (`.iso`, ULJM-06226), takes the game out of it and starts. On a computer
it then also recompiles the game for that computer, once, which takes some minutes. If that is stopped or fails,
and always on phones, where programs may not make code, the game runs in an interpreter
(`src/host/interp.c`): the same game, with more work for the processor. Nothing is downloaded or sent.

Without a saved game, "Press Start" leads straight to the main menu. The first time there, the game asks for your player name, whether
to upload your scores to the online ranking, whether to run the graphics benchmark, and whether to play the tutorial. All of it can be changed
or done later: the first three in Settings, the tutorial in the main menu.

"Setup and consoles" in Settings, under General, opens that page again. On a computer it also builds the 3DS and the PS2 version
from your disc into a folder you choose; it converts the movie and all songs, so give it several minutes. The PS2 version cannot
be built on 32-bit Linux, and there the program python3 has to be installed for the rest.

## State

| Part | State |
|---|---|
| Opening movie, title, menus | Work |
| Rhythm game | Works: character, stage, notes, lyrics, score and results. Not every song has been played to the end |
| GUMI's Room | Works: talking, presents, outfits, gallery, player, diary, and placing, moving and clearing what is on the walls, the floor and the shelf |
| My Data | Opens and draws |
| Saving and loading | Work, from Save/Load in the menu too; saves are kept in `data/ms` |
| Tutorial | Works |
| Shop, options | Open and draw |
| Diary | Works, in English too |
| Playlists in the player | Can be edited and renamed |
| Typing: nickname, comment, names of playlists | Works, with the system's own input methods on a Mac, with a keyboard on the screen or a real one elsewhere |
| Online play | VS and co-op for up to four players, over the internet or on one network. Tested with copies on one Mac and simulated delay and loss, not yet between homes |
| Downloaded songs, data install | Not supported. Their menus are taken out |
| Graphics | Drawn as sharp as the window is large, with menu text and buttons redrawn in high definition, at a steady 60 frames a second, or up to what the display has |
| Controllers | Xbox, PlayStation and Nintendo, and the keyboard. The game shows the buttons of the one in use |
| Discord | Shows the menu or song, how far it is and the score. See below |
| Mods | Textures, models and songs |
| Sound | Music and effects, with every feature of the PSP's sound chip, reverb and noise included |
| Language | English and Japanese, switched while playing. English at first, unless the system is in Japanese |

## Building

Everything is built on a Mac. This is the version for that Mac itself, which the others start from.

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

### For the other systems

    tools/toolchains.sh libraries windows       once: what it takes. See the list at the top of that file
    tools/deps.sh windows-x64                   once: SDL3 and FFmpeg for that system
    tools/cross.sh windows-x64                  the program
    tools/package.sh windows-x64                with the game's files, ready to play: dist/windows-x64

The systems are `mac-arm64`, `mac-x64`, `windows-x64`, `windows-x86`, `windows-arm64`, `linux-x64`, `linux-x86`,
`linux-arm64`, `android-arm64`, `ios-arm64` and `ios-sim-arm64`. For Linux, run `deps.sh` and `cross.sh` in the virtual machine:
`limactl shell megpoid -- tools/deps.sh linux-x64`. The consoles need only the last step, `tools/package.sh 3ds` or
`tools/package.sh ps2`, after the parts of that name of `toolchains.sh`.

What is in `dist` holds the game, except for `dist/installers`, so it is for you alone.

#### iPhone and iPad

This needs Xcode with its iOS platform, and `python3 -I tools/make_icons.py appicon.jpg build/icons` once if `build/icons/ios` is
missing. `tools/deps.sh`, `cross.sh` and `package.sh` with `ios-arm64` then make `dist/ios-arm64/Megpoid the Music#.ipa`.

Apple's devices start only what is signed for them. Either give the `.ipa` to a program that signs it with your
Apple Account as it installs it, or, with a certificate and a provisioning profile of your own, let `package.sh` do it:

    IDENTITY="Apple Development: ..." PROFILE=my.mobileprovision tools/package.sh ios-arm64
    xcrun devicectl device install app --device <name> <the app, unpacked from the .ipa>

To try it without a device, build `ios-sim-arm64` the same way and run `tools/ios_sim.sh "iPhone 17"`.

"Look nearby" for rooms on the same network may find nothing on a device: iOS lets an app call out to a whole network only with a
right Apple grants on request. Room codes do not need it.

| System | How to start it | Saves and settings |
|---|---|---|
| macOS | Open the app | `~/Library/Application Support/Megpoid the Music#` |
| Windows | `Megpoid the Music#.exe`, beside its folders | `%APPDATA%\Megpoid the Music#` |
| Linux | `Megpoid the Music#`, beside its folders. `add-to-menu.sh` puts it in the desktop's menu | `~/.local/share/Megpoid the Music#` |
| Android | Install the `.apk` | In the app; they go with it when it is uninstalled |
| iOS | Install the `.ipa`, see above | In the app Files, under On My iPhone, Megpoid the Music#. They go when the app is deleted |
| 3DS | From the Homebrew Launcher | Beside the program on the SD card |
| PS2 | The disc image, or the `.elf` | `MEGP-39010` on the memory card in slot 1 |

Started by `tools/run.sh`, the game keeps them in `data` instead, which the rest of this text says.
A save has the same form everywhere: copy its folder in `ms/PSP/SAVEDATA`.

### Installers

    PLAYER=1 tools/cross.sh windows-x64         the program without the game, which can be handed on
    tools/kit_consoles.sh; tools/kit_ps2dev.sh  once: what the player's computer needs for the 3DS and PS2 versions
    tools/kit.sh windows-x64                    what it needs to recompile the game: a C compiler, Python and the recompiler
    tools/installer.sh windows-x64              dist/installers

`tools/version.sh 1.2.0` sets the version, which is in the file `VERSION`. Settings shows it at the foot, and every installer carries it.
After committing, `tools/version.sh tag` makes the git tag `v1.2.0`; `git push origin main v1.2.0` puts both on GitHub. `installer.sh`
refuses a version whose tag is already on another commit.

Phones need no kit. The kit has to be made again whenever `installer.sh` says so. Each installer is searched for parts of the game
(`tools/nothing_of_the_game.py`) before it is done.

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

On a phone or tablet the buttons are on the screen, until a controller is used.

Esc, and Back on Android, goes back in menus and pauses a song. F2 switches the language, F11 the full screen. Every button in the table except the analog stick can be
changed in Settings, under Controls. Other makes of controller are shown as Xbox.

Where the game asks for a name or a comment, a prompt of the Mac's opens with the text there is now. Type as
in any other app; letters the game's Shift-JIS lacks, such as emoji, are left out. Return confirms and Esc
leaves the text as it was, as do Circle and Cross on a controller. A nickname or playlist name cannot be empty.

## Playing online

Online Play in the main menu has two kinds. In both, one player opens a room and up to three join it.

### VS

Everybody plays the same song, each with notes of their own. Your bar is the lowest, the others' are stacked
above it and show what they hit and miss, with their scores beside them. The highest score wins the crown.

1. Choose Online Play, VS, Open a room. The room's code appears and is on the clipboard: send it to your
   friends. Triangle in the room shows and copies it again.
2. The others choose Online Play, VS, Join a room, Enter a code, and paste it. "Look nearby" finds rooms on
   the same network without one.
3. Everybody votes for a song and a difficulty. The most votes win, and chance decides a tie. The song begins
   when all have voted, or when the host presses Start.
4. After the result the room goes on with the next vote, for as long as you like. It counts wins and total
   scores, and Square shows everybody's best score in every song played.

Songs need not be unlocked, nobody fails, and nobody can pause; Start asks whether to leave. Songs from mods can be
voted for if all have them. Those who leave do not stop the others, unless it is the host.

### Co-op

The game's own: the life bar is shared, and the result is everybody's together. All need the song unlocked. The
host chooses Online Play, Co-op, Host, a song and a name for the room, and presses Start when everybody is in the
list. The others choose Co-op, Join. A room is for one song, and the next one has a new code.

### Connections

There is no server and no account: the players' computers talk to each other directly, encrypted with a key
that is part of the code. So a code tells whoever has it the host's internet address; give it only to
people you trust.

If a friend can't join:

- Their copy says so after a few seconds and gives them a short code. The host presses Triangle, chooses "A friend
  can't join" and enters it. Both routers are then opened from the inside, which most allow.
- If that fails too, let somebody else be the host, or forward UDP port 37620 on the host's router to the
  host's computer.

A distant connection does not make the notes late: every copy plays the song by itself, started at the same
moment by a shared clock. Only what you see of the others, their scores and the shared life, comes as late
as the connection is slow.

To find its own address a host asks a public STUN server (Google's or Cloudflare's), and it asks the router to
let players in. Nothing about you or the game is sent to them.

### Your name

The others see the nickname of your saved game, or a name you choose: "Player name" in Settings, under General, or "Change name"
in the first dialog of Online Play. It is used in VS, in co-op and in the online ranking. Empty means the nickname again.

## Online ranking

"Ranking" in the main menu shows the best scores of everybody for each song and difficulty, and where you stand. Left and
right change the difficulty.

Your scores are sent only if you agree: the game asks at the first start, and "Upload high scores" in Settings
turns it on or off. Then every song cleared alone or in VS counts, and the bests of your saved game are sent once. What is sent is
your name, the score, the combo and the judgements. Without a connection they are kept and sent later. Options on the ranking
page changes the name and deletes everything of yours from the server.

## Settings

Settings is a button of the main menu. It works with the keyboard, a controller, the mouse or touch, and everything is kept in `data/settings.ini`.

- **Graphics**: "Auto-detect settings" plays a song by itself for about a minute and picks the finest picture this
  device draws without missing a frame, at the display's rate: 60, 120, 144 Hz or whatever it has, and sets that as the
  frame rate. If a fast display is too much even for the plainest picture, it settles for a steady 60. Below it: resolution, supersampling, anti-aliasing, texture filtering, frame rate, frame interpolation,
  vertical sync, high-definition or original text and buttons, aspect ratio, full screen, FPS.
- **Controls**: the buttons of the keyboard and of controllers.
- **General**: language, how song lyrics are written, subtitles, which buttons are shown, Discord status, unlocking everything, quit.
- **Mods**: each mod on or off, saving the game's textures.

"Unlock everything" is for testing. While it is on, every song, difficulty, outfit, item, title, diary page
and gallery picture is open, and presents and rhythm items never run out. None of that is saved: turned
off, or in the saved game, there is only what was earned. Scores are saved as usual. An outfit GUMI wears
or furniture placed in the room stays when it is turned off. (`src/host/unlock.c`)

### Frame rate

| Frame rate | What it does |
|---|---|
| 30 | As on the PSP |
| 60 | The first setting: everything at a steady 60 |
| 90, 120, 144, 165, 240 | Locked to that; offered if the display has it |
| The display's | As many as the display shows |

The game itself makes 60 frames a second at most. Above that, "Frame interpolation" draws the frames in between,
from where things were and where they are now.

The rhythm game plays the same at all of them. Hits are judged on a clock of their own, 60 times a second,
whatever is drawn, and the notes reach their mark at the same moment of the music. The notes are not placed by
frames either, but from the time of the song, evened out, at the moment each picture is shown (`src/host/notes.c`).

## English

The game starts in English, or in Japanese if that is the system's first language. F2, or Settings, switches at any time.

English covers menus, messages, items, conversation, the diary, song names and the labels that are
pictures. The staff roll and names you typed yourself stay as they are. With
`MEGPOID_RENDERER=software` the picture labels, too, stay Japanese.

The PS2 version has it too: the right stick pressed, or SELECT with L1 and R1 held, switches. Its picture labels are
drawn when it is built (`console/tools/pictures.sh`, on a Mac), and `console/ps2/english.c` puts them in place. It has
no subtitles, and the song lyrics stay Japanese.

The translations are in `src/text/english.tsv` (text) and `src/text/pictures.tsv` (pictures). The
Japanese is not in them, only a hash of it. To change or add one, play with
`MEGPOID_TEXT_LOG=<file>`, which collects the strings that have no translation, write the pairs to a file
outside the repository, run `tools/add_english.py <file>` and build again.

### Song lyrics

"Song lyrics" under General shows them in Japanese, in romaji or in English. The Japanese is read from the
game's files, and romaji is made from it by rule, so a rare reading can be wrong. English lyrics are not
part of this project: they belong to their authors. If you have some, put them in.

The first start writes a file for each song, `data/lyrics/S001.tsv` to `S030.tsv`, with a line for each
line of the song: Japanese, romaji and English, with a tab between them. Fill in the English, or correct the
romaji, and start again. A line without English shows romaji.

### Subtitles

What GUMI says is shown at the foot of the window in the language of the game. The voices are recognised by
their sound (`src/host/caption.c`). The game's files do not say what is said in 11 of the 37 lines
(`SYS001` to `SYS007`, `SYS011`, `SYS013`, `SYS014`, `SYS017`), so those have no subtitle. For the song of the
opening movie, `data/lyrics/OPENING.srt` is shown if you make one.

## Discord

With the Discord app running on the same computer, your status shows whether you are in the menus or in a
song, how far you are and your score. There is nothing to set up. General in Settings says
whether it is connected, and turns it off.

## Mods

A mod is a folder in `data/mods`. Settings lists them and opens the folder. New mods, and changes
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
- By content: turn on "Dump textures" under Mods and play. Each texture shown is written to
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
| `MEGPOID_SET="msaa=0 frame_rate=0"` | Settings for one run, by their names in `settings.ini` |
| `MEGPOID_SONG="<difficulty> [song]"` | Plays a song by itself, once the main menu is reached. The difficulty is 1 to 4 |
| `MEGPOID_HZ=144` | As if the display had that rate |
| `MEGPOID_ICONS=<file>` | Writes where each note is in each picture, for `tests/notes.py` |
| `MEGPOID_ROWS=<file>`, `MEGPOID_FRAMES=<file>` | Write where each piece of a picture is and was, and when each frame was ready, for `tests/list.py` |
| `MEGPOID_MOMENTS="<folder> 1"` | Saves the picture at every second of the song's music, to compare with a PSP's at the same moments |
| `MEGPOID_RENDERER=software` | The CPU renderer, at 480x272 |
| `MEGPOID_LANG=en` or `ja` | The language to start in |
| `MEGPOID_LOCALE=ja` | As if the system were in that language, for a first start |
| `MEGPOID_REVERB=hall` | Adds reverb to the sound effects: `room`, `studio-small`, `studio-medium`, `studio-large`, `hall`, `space`, `echo`, `delay` or `pipe` |
| `MEGPOID_NET_SIM="100 20 3"` | Makes the connection worse: delay one way and its variation in ms, and percent of packets lost |
| `MEGPOID_SCORES=http://localhost:8787` | Another server for the online ranking |
| `MEGPOID_HOME`, `MEGPOID_ISO`, `MEGPOID_TO` | For the setup: where the game's data goes, and the answers to its two file dialogs |
| `MEGPOID_NET_OFFLINE=1` | Online play among copies on this computer only; no STUN server or router is asked |

The game itself never turns reverb or noise on, so without `MEGPOID_REVERB` it sounds as it does on a
PSP.

## How it works

`tools/build.sh` runs these in order:

- `tools/prepare_elf.py` relocates the program to its address in memory.
- psprecomp's `allegrexrecomp` turns it into C.
- `tools/fix_generated.py` corrects vector branches, vector constants and float conversions that the recompiler gets
  wrong, and stops the build if it finds one it does not know.
- The C is compiled with psprecomp's runtime and the host in `src/host`.

psprecomp itself is not modified. Where it falls short for this game, the host replaces a firmware
call (`firmware.c`, `atrac.c`, `screen.c`), the sound mixer (`sas.c`) or the renderer (`render.c`,
`render_soft.c`), or makes a thread that never waits give way (`preempt.c`). `CMakeLists.txt`
lengthens its movie queue, gives its GE the command that copies a picture, and puts `vtfm.c` before one of its vector
instructions, which had the matrix the wrong way round. The PSP's on-screen keyboard is `osk.c`, its dialogs for saving and loading are
`save.c` and `dialog.c`, and `list.c` keeps the song list quick.

Online play replaces the game's own, which was made for two PSPs in one room and gives up on a slow
connection. `link.c` carries a table of small records between the players over UDP; every packet has all that
the other side has not confirmed, so a lost one costs no time. `session.c` puts it in place of the
game's session and makes room for four players, and `room.c` has the dialogs about codes.
VS is `versus.c`, with its rules in `match.c`, its pages in `lobby.c` and the others' notes in `bars.c`.
`welcome.c` has the first start. `pace.c` keeps the frame rate. `stage.c` starts and ends songs for it, and for `bench.c`, which finds the best graphics settings.

`render.c` decides what is drawn and `gpu.h` is what it asks of a graphics system: `gpu_metal.m`,
`gpu_d3d11.c`, or `gpu_sdl.c` for Vulkan. The screens on some stages show the stage: the game copies its picture for
them, and `render.c` draws that once more into a texture. `src/port` has the rest of what differs between systems, and `touch.c`
the buttons on a phone's screen.

The consoles are too slow for C made from the game, so `console/to_arm.py` and `console/to_ee.py` turn its program
into ARM11 and Emotion Engine assembly, with each register of the PSP in one of the console's. The vector unit's
instructions become C, a run of them at a time (`console/vfpu_runs.py`). psprecomp's firmware is compiled as it is
against the registers and memory of `console/rt`, which also has the threads and reads the display lists.
`console/3ds` and `console/ps2` draw, and `console/tools` converts the songs and the movie to forms they can play.

The 3DS's lower screen is `console/3ds/lower.c`. It finds out what the game is doing from its memory (`lower_look.c`) and
presses the game's buttons for a touch, so the game itself is unchanged. Its words are in `lower_text.h`; its letters
and shapes are drawn beforehand by `console/tools/lower_art.c`, and none come from the game. The logo
there, and on the title screen of the other versions, is drawn from the shapes in `tools/logo.py`, which writes
`src/art/logo.svg` and `src/art/logo.h`.

For English, `tools/fix_generated.py` puts a hook in the game's five text routines, and `text.c` draws
the translation there with the game's own font, squeezed or wrapped to fit.

The menu text and buttons are redrawn while the game runs (`art.c`), with the M PLUS Rounded 1c font in
`assets/fonts`; none of the game's own pictures are in this repository. `input.c` knows the controllers,
`menu.c` draws Settings, `mods.c` and `song.c` put mods together with the game's archives in
`data/cache`, and `discord.c` talks to Discord.

`tools/decompile.sh` prints Ghidra's decompilation of chosen functions (`brew install ghidra`).

## Testing

    tests/smoke.sh        recompiles, builds and runs a small made-up program; needs no game files
    tests/host.sh         controllers, remapping, typed text, the rules of VS, online play over a bad connection, data files,
                          archives, the online ranking's lines, the camera's vector instruction, and all models through glTF and back
    tests/notes.sh        plays a song at several frame rates at once and measures how evenly the notes move; needs a saved game
    tests/list.sh         scrolls through the song list in several ways at once and checks that no row jumps and no frame is late; needs a saved game
    (cd server && npm test)   the server of the online ranking, on this computer
    tests/sas.sh          checks the sound mixer: samples, pitch, envelopes, noise, reverb
    tests/vfpu_runs.py    compares the consoles' vector code with psprecomp's; needs console/to_ee.py to have run
    tests/lower.sh        the 3DS's lower screen on this computer: what touches do, and pictures of all its pages
    tests/3ds.sh          plays the 3DS version by script in Azahar, and tests/ps2.sh the PS2 version in Play!
    tests/3ds_hw.py       the same on a real 3DS over Wi-Fi (HW=1 tools/3ds.sh builds for it); it says how at its top
    tests/pcsx2.sh        plays the PS2 version in PCSX2, with your console's BIOS in ps2/ and a memory card

The game can be played by script, with no window, for a number of seconds:

    HIDDEN=1 MEGPOID_DATA=/tmp/t MEGPOID_SHOTS=2 MEGPOID_KEYS="4:start 7:start 9:start" tools/run.sh 20

`MEGPOID_KEYS` holds `time:button` or `from-to:button+button`; `language` switches the
language. `MEGPOID_SHOTS` saves a picture every
so many seconds under `MEGPOID_DATA`, and `2@30` starts after 30. `MEGPOID_TYPE="GUMI|<back>"` is what to enter each time the game asks for a text, `<back>`
to cancel; with no window and nothing left to enter, it is cancelled. The report at the end counts bad memory accesses, missing
functions and firmware calls that are not implemented; all three should be 0.

## No game files here

Neither the game nor the C generated from it may be committed or shared. Both stay in `build/` and
`data/`, which git ignores. The pictures in `docs/images` are screenshots.
