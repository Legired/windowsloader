# windowsloader

<img src="res/windowsloader.png" width="96" alt="windowsloader's logo">

Runs Windows arcade games (Sega Europa-R, RingEdge, RingWide, Nu, ALLS, Namco System ES3, Taito Type X,
Konami, Raw Thrills...) on a PC, with the cabinet's hardware emulated: I/O boards, drive board and force
feedback, dongles, card readers and network. It is the Windows counterpart of
[linuxloader](https://github.com/njz3/linuxloader) and keeps its conventions.

The game runs unchanged, from its own folder: the launcher starts it and injects a DLL, which takes the
Windows functions the game uses to reach its hardware.

- [Quick start](#quick-start)
- [Supported games](#supported-games)
- [Use](#use): [command line](#command-line), [settings](#settings-files), [display](#display),
  [controls](#controls), [force feedback](#force-feedback), [link](#link-between-cabinets),
  [write folder](#write-folder), [network outputs](#network-outputs), [languages](#languages),
  [problems](#when-something-goes-wrong)
- [Build](#build)
- [License](#license) and [thanks](#thanks)

## Quick start

1. Unpack the archive, for example in `C:\Arcade\Emulators\windowsloader`, and put the games in a `games`
   folder beside it (or choose another folder in the picker).
2. Start `windowsloader.exe`: the picker lists the games it finds. Enter or a double click plays one.
3. In the game, **Tab** opens the settings menu: display, game options, controls, force feedback.

Default keys: 5 coin, 1 start, F2 test, 9 service, Escape quits, F11 or Alt+Enter full screen.

## Supported games

[GAMES.md](GAMES.md) has one sheet per game: its options, controls, force feedback, link and known limits.
This table gives the programs windowsloader knows (`windowsloader --list-games` prints them too). "Plays":
whole games played; "with reservations": something is missing, see the game's sheet; "in progress": the
race alone.

The CRC32 is that of the known copy, for information: another one is played too, except for the Raw Thrills
games, Crazy Speed Arcade and Road Fighters 3D, which are recognized by it. "—": not known.

| Game | Version | Program | CRC32 | Status |
|---|---|---|---|---|
| Sega Rally 3 | — | `Rally.exe` | `9228B72E` | plays |
| Daytona Championship USA | 171221 | `Daytona.exe` | `08823BEF` | plays |
| Daytona Championship USA New Season Edition | 190306 | `Daytona.exe` | `9650CBB4` | plays |
| Ford Racing Full Blown | — | `fordracing.exe` | `EB788677` | plays |
| Initial D Arcade Stage 6 AA | — | `id6_dump_.exe`, `InitialD6_GLW_RE_SBUU.exe` | `0C422DA1` (`id6_dump_.exe`) | plays |
| Initial D Arcade Stage 7 AAX | — | `InitialD7_GLW_RE_SBYD_dumped_.exe`, `InitialD7_GLW_RE_SBYD.exe` | `2B7DF1BC` (`InitialD7_GLW_RE_SBYD_dumped_.exe`) | plays |
| Initial D Arcade Stage 8 Infinity | — | `InitialD8_GLW_RE_SBZZ_redumped_.exe`, `InitialD8_GLW_RE_SBZZ_redumped4k_.exe` | `56544E57` (`InitialD8_GLW_RE_SBZZ_redumped_.exe`) | plays |
| GRID | 1.1 | `GRID.exe` | `264E2CCF` | plays |
| DiRT Showdown | 1.2 | `Showdown.exe` | `879BB2CD` | plays |
| K.O. Drive | — | `M-DriveR_RingWide.exe`, `M-DriveR_RingWide 1080P.exe`, `M-DriveR_RingWide original.exe` | `0C2B0515` (`M-DriveR_RingWide.exe`) | plays |
| Sonic & Sega All-Stars Racing | — | `game.exe` | `CEDBD852` | plays |
| Sega Racing Classic | — | `d1a.exe` | `FC87F309` | plays |
| Let's Go Safari | — | `GameSampR_RingWide.exe` | `02E0DDB6` | plays |
| Battle Gear 4 Tuned | 2.8 | `game.exe`, `game4.exe` | `D379A14B` (`game.exe`); English translation BG4Tuned_Translation_v5: `74F40C60` (`game.exe`, km/h) | plays |
| Battle Gear 4 | — | `game.exe`, `game4.exe` | `282C6BB7` (`game.exe`) | plays |
| Chase H.Q. 2 | — | `game.exe` | `BE64D00F` | plays |
| D1GP Arcade | — | `game.exe` | `55A0BD9D` | plays |
| Valve Limit R | — | `launcher.exe` | `919C4D69` | plays |
| Wacky Races | — | `launcher.exe` | `52FD5DFD` | plays, with reservations |
| GTI Club: Supermini Festa! | — | `gti3.exe`, `gti3japkey.exe` | `C0F782AF` (`gti3.exe`) | plays |
| Wasteland Racers 2071 | 1.6 | `Arcade.exe` | `A6CD1034` | plays |
| Mario Kart Arcade GP DX 1.18 | 1.18 | `MK_AGP3_FINAL.exe` | `280295A6` | plays |
| Mario Kart Arcade GP DX 1.05 | 1.05 | `MK_AGP3_FINAL.exe` | `C7BD1948`, `3CED423E` | plays, with reservations |
| Mario Kart Arcade GP DX 1.06.35 | 1.06.35 | `MK_AGP3_FINAL.exe` | `81D94584` | plays, with reservations |
| Mario Kart Arcade GP DX 1.06 (USA) | 1.06 | `MK_AGP3_FINAL.exe` | `2A5F62F3` | plays, with reservations |
| Mario Kart Arcade GP DX 1.10 | 1.10 | `MK_AGP3_FINAL.exe` | `4D386327` | plays |
| Crazy Ride | 1.9.0 | `CrazyTaxiGame-Win64-Shipping.exe` | `0C97E693` | plays |
| Storm Racer G | — | `racing.exe` | `E5A27313` | plays, with reservations |
| Storm Rider | 1.2.6 | `motobike.exe` | `ED34CEB0` | plays |
| Initial D Arcade Stage Zero Ver.1.31 | 1.31 | `InitialD0_DX11_Nu.exe` | `CF32AFCE` | plays, with reservations |
| Initial D Arcade Stage Zero Ver.2 | 2.30 | `InitialD0_DX11_Nu.exe` | `C7F92CFF` | plays, with reservations |
| Frenzy Express | — | `xwin.exe` | `DBAF1475` | plays |
| Initial D THE ARCADE | — | `GameProject-Win64-Shipping.exe` | — | to try |
| Sega World Drivers Championship | — | `Todoroki-Win64-Shipping.exe` | `3A971F3C` | plays, with reservations |
| Wangan Midnight Maximum Tune 6 | — | `wmn6r.exe` | `C4B9C773` | plays, with reservations |
| Wangan Midnight Maximum Tune 5 DX+ | — | `wmn5r.exe` | `32E089BC` | plays, with reservations |
| Wangan Midnight Maximum Tune 5 | — | `wmn5r.exe` | `51060B63` | plays, with reservations |
| Road Fighters 3D | — | `jgt.dll` (run in `wl_avsboot.exe`), `jgt_link_cab2.dll` | `68306E6F` (`jgt.dll`), `94023423` (`jgt_link_cab2.dll`) | plays |
| Crazy Speed Arcade | — | `Client_r.exe` | `42B6AC2D` | plays |
| Thrill Drive 4: Crazy Streets | — | `td4.exe` | `D363889F` | plays |
| NASCAR Team Racing | 2.0.2 | `NASCAR_GVR.exe` | `BEBCEA21` | in progress |
| NASCAR Racing | 1.1 | `NASCAR_GVR.exe` | `999502FC` | in progress |
| Need for Speed Underground | 1.1 | `UndergroundGVR.exe` | `9442A1EA` | in progress |
| Need for Speed Heat Takedown | 210212R | `Game.exe` | `B27EF839` | plays, with reservations |
| The Fast and the Furious | — | `sdaemon.exe` | `9AEBF60F` | plays |
| The Fast and the Furious Drift | — | `sdaemon.exe` | `8467C744`, `8DB683D1` | plays |
| The Fast and the Furious Super Bikes | — | `sdaemon.exe` | `25ED956B` | plays |
| The Fast and the Furious Super Bikes 2 | — | `sdaemon.exe` | `66E8AD40` | plays |
| The Fast and the Furious SuperCars | — | `sdaemon.exe` | `B01B9D7D` | plays |
| Nicktoons Nitro Racing | — | `sdaemon.exe` | `EC2F7B39` | plays |
| H2Overdrive | — | `sdaemon.exe` | `30E58AB0` | plays |
| Dirty Drivin' | 1.14 | `sdaemon.exe` (`-WinPC -Windowed -r 1360x768`) | `A933D4E5`, `2163043D` | plays |
| Cars | — | `sdaemon.exe` | `E0444E25` | plays |
| Batman | — | `sdaemon.exe` | `0F66E24E` | plays |
| Winter X Games SnoCross | 1.58 | `sdaemon.exe` | `873E033B` | plays |

## Use

### Command line

```
windowsloader                                       the game picker
windowsloader [options] <game.exe> [game arguments...]
```

| Option | What it does |
|---|---|
| `--fullscreen` | Lets the game switch the display to full screen (default: kept in a window) |
| `-c`, `--config <file>` | Another settings file than `windowsloader.ini` |
| `--set SECTION.KEY=VALUE` | Overrides one setting, for example `--set Display.ASPECT_RATIO=4:3_CROP`; repeatable. `Game.KEY` is an option of the game started |
| `--write-dir <folder>`, `--seed-dir <folder>` | See [Write folder](#write-folder) |
| `--log <file>`, `--quiet`, `--debug` | See [When something goes wrong](#when-something-goes-wrong) |
| `--list-games` | The known games: short name, version, program, CRC32 |
| `--version` | One line, for example `windowsloader 0.1.0-20261217-1-njz3 FFB Edition (32-bit)` |

`--help` gives the others, for tests and automation. Road Fighters 3D is a DLL: give `jgt.dll` as the game.

### The picker

It looks for games in `[Launcher] GAMES_DIR`, else in a `games` folder beside the launcher or one or two
levels up. The field at the top, or "Choisir...", takes another folder. A picture is shown when the game's
folder has `snap`, `title`, `art`, `cover` or its own name as `.png` or `.jpg`.

Arrows or a gamepad choose, Enter plays, O (the gamepad's Y) opens the game's settings, F5 scans again,
Escape quits.

The game's settings window has the Tab menu's pages that do not need the running game: display, game
options, controls, force feedback, network outputs and about. "Sauvegarder" writes to the file the game
reads (its `<short name>.ini` when it has one, else `windowsloader.ini`), "Sauvegarder pour ce jeu" to its
own `<short name>.ini`; controls and force feedback go to `controls.ini`, shared by all games. The controls
page lists the keyboard and the controllers connected, each with "Lier": the Tab menu's own page (bind by
pressing the key, button or axis, add, unbind, default, the live input values), written to `controls.ini` at
once, in the game's own section (`[Driving.<short name>]`) for a key it has there. The JOY numbers are the game's ([ControllerGUIDs] first, then Windows' order); a real IO4 board is
found by the game only. Every game's rows are listed there (the game's own table is only known once it
runs). The bindings can also be typed in `controls.ini`'s syntax, written by "Sauvegarder". The live values
of what the game gets, the boards' serial ports and the outputs list are only in the game's Tab menu.

A right click on a game opens its menu: game settings, create a launch file (`<title>.bat` beside
`windowsloader.ini`, so in the write folder when there is one, which starts the game as the picker does), launch, open the game's folder, open its own
`<short name>.ini` when there is one.

"Afficher les jeux absents" above the list (`[Launcher] SHOW_MISSING_GAMES`) also lists the games
windowsloader knows that are not in the games folder, greyed: their sheet can be read, they cannot be started.

### Settings files

- `windowsloader.ini`: the settings. `controls.ini`: the keys and buttons. Both are beside the launcher and
  made at the first start. Each setting has its explanation and its default in a comment above it.
- An update adds the settings an existing file lacks and keeps your values.
- A game's options are in its section, `[Game.<short name>]` (`[Game.grid]`). The short names are in
  [GAMES.md](GAMES.md).
- `<short name>.ini` beside `windowsloader.ini` (`gticlub3.ini`) is read instead of it for that game. The
  menu's "Sauvegarder pour ce jeu" makes it.
- `[Launcher] SETTINGS_MENU = false` keeps Tab from opening the menu, for a public cabinet.
- `[Network] KEYCHIP`: the keychip your online server gave this cabinet, for a server that refuses the ones it
  does not know: the 11 characters it shows (`A69E01K0427`), or the full 16 (`A69E-01K04270000`). The Tab menu's
  and the picker's game options have it too, beside the card number. `KEYCHIP` in a game's section wins.
  windowsloader tells it to the server for every game with a server set; the ALLS, Nu and RingEdge games also
  present it as their own. The log says whether the server took it, and holds the keychip: take it out before
  you share a log. Empty, or a game with no server set: nothing changes.

### Display

`[Display]` in `windowsloader.ini`, or the menu's display page:

| Setting | Values (default first) |
|---|---|
| `DISPLAY_MODE` | `WINDOW`, `FULLSCREEN`, `BORDERLESS`, and the same with `_STRETCH` |
| `ASPECT_RATIO` | `ORIGINAL`, `4:3`, `16:9`, and these two with `_LETTERBOX` (black bars), `_STRETCH` (deformed) or `_CROP` (cut) |
| `WIDTH`, `HEIGHT` | `AUTO`, or the size the game draws at |
| `MONITOR` | `AUTO`, or the number of Windows' display |
| `VSYNC` | `GAME` (what the game asks), `ON`, `OFF` |
| `KEEP_ACTIVE` | `true`: the game goes on when another window is in front; `false` |
| `PRESENT` | `DIRECT`; `GDI`, much slower, for a PC which shows nothing with `DIRECT` |

The other settings are explained in the file.

**Small screens and CRTs.** Some games refuse a screen smaller than they need (Crazy Ride, Sega World Drivers
Championship, Sonic & Sega All-Stars Racing...). They are told a larger one, and their picture is put on the
real one. `VIRTUAL_DISPLAY` in the game's section sets it: `AUTO`, a size (`1280x720`) or `OFF`. On a
super-resolution CRT, use `BORDERLESS_STRETCH` with `ASPECT_RATIO = 4:3`. A size above the real screen's
(`2560x1440`) gives a sharper picture in the games which draw at the screen's size.

**Two graphics cards.** A Direct3D 11 game gets the one with the most memory. Set the environment variable
`WINDOWSLOADER_GPU=default` to keep Windows' choice.

### Controls

The menu's controls page lists the keyboard and each controller. "Lier" opens a device's page: choose an
action, then press the key or move the axis. "Ajouter" adds a second input, "Délier" removes them,
"Défaut" puts the default back. Changes are saved and taken at once.

| Action | Default key | | Action | Default key |
|---|---|---|---|---|
| `P1_Coin`, `P2_Coin` | 5, 6 | | `Test` | F2 |
| `P1_Start`, `P2_Start` | 1, 2 | | `P1_Service`, `P2_Service` | 9, 0 |
| `ViewChange` | V | | `View1` to `View4` | B, N, M, comma |
| `ExitGame` | Escape, or Start + Back on a gamepad | | | |

- `controls.ini` counts a joystick's buttons from 0; the menu shows them from 1, as Windows does
  (`[Input] BUTTONS_FROM_ONE`).
- The keyboard is read only while the game's window is in front, unless `[Input] KEYBOARD_BACKGROUND = true`.
- `[Config] Axis_Key_Ramp` and `Axis_Key_Return` set how fast a key moves the wheel or a pedal, in ms.
- **One game only**: a section named after the game, `[Driving.swdc]`, replaces the keys it gives for that
  game. The menu shows the common sections only.
- **Sega IO4 board** (837-15257) on USB: it is read as a controller, to bind like the others.
  Its ADCs are axes 0 to 7, its switches buttons 0 to 31, its coin chutes buttons 32 and 33.
- **Real boards** on a serial port can replace the emulated ones: `[Emulation] EMULATE_JVS = false` with
  `[Paths] JVS_PATH = COM5`, or `EMULATE_DRIVEBOARD = false` with `SERIAL_<n>_PATH`.
- **Camera** (Daytona, Mario Kart DX): the game's `CAMERA` option is `AUTO` (the PC's camera, else an emulated
  one), `PICTURE` (the emulated one, which shows the `CAMERA_PICTURE` file) or a camera's name.

### Force feedback

On the menu's force feedback page, or in `controls.ini`, `[Config]`:

- `FFB_Device`: `AUTO` (player 1's wheel; when it has no constant force, a button box or pedals as player 1,
  the first device that has one) or a device's name. It may be another device than the one the steering is read
  from. Effects the device drops by itself (Windows taking a wheel's exclusive access back while the game
  runs) are started again within a quarter second.
- `FFB_Strength`: 0 to 200 %, for all the effects.
- `FFB_Invert`: 1 when the wheel pushes the wrong way.

`[ForceFeedback]` in `windowsloader.ini` sets each kind of effect, 0 to 200 %: `FFB_GAIN_CONSTANT` (the
game's torque), `FFB_GAIN_SPRING`, `FFB_GAIN_DAMPER` and `FFB_GAIN_SINE` (vibration). Some games also have
their own strength and damper, in their options: try them first when a wheel swings by itself.

### Link between cabinets

[GAMES.md](GAMES.md) says which games link, how many cabinets, and how a linked race starts.

1. Put the PCs on the same local network, each at a fixed address.
2. On each PC, write **the same** `LINK` line in the game's section, cabinet 1 first. Leave `CABINET = 0`:
   each PC finds its number from its own address.

   ```ini
   [Game.grid]
   LINK = 192.168.1.21, 192.168.1.22
   CABINET = 0
   ```

3. Let the game's program through Windows' firewall on each PC (UDP and TCP). Wacky Races, D1GP, Valve
   Limit R, Chase H.Q. 2 and Wasteland Racers also need Windows' DirectPlay feature.
4. Start the game on every cabinet.

`LINK = AUTO` needs no address: the cabinets find each other on the network (UDP 50765, to let through the
firewall) and take their numbers in the order they start. It is not for Daytona Championship USA nor Initial
D Zero. `LINK_NET = 192.168.1` chooses the network card. `LINK = OFF`, or empty: the cabinet plays alone.

When the cabinets do not find each other, check the firewall first, then that the `LINK` lines are the same.
The log's `link:` lines tell the cabinet's number and the traffic with the others.

Initial D's in-store battle, with a two-cabinet example, in French: [COMBAT-MAGASIN.md](COMBAT-MAGASIN.md).

### Write folder

By default a game writes in its usual places. With `[Paths] WRITE_DIR` (or `--write-dir`), everything is
written in that folder, and the launcher's and the games' folders are only read: for a disk under a write
filter (UWF), or games on a share.

- Its root holds `windowsloader.ini`, `controls.ini` and the log. **Change these copies**, not the files
  beside the launcher.
- `<short name>\` holds what each game writes, under its full path, with `appdata`, `temp`, `programdata`
  and `windows` for the system's folders.
- When the folder cannot be written, the game still runs, but nothing is saved; a notice says so for 20 s.

`[Paths] SEED_DIR` (or `--seed-dir`) names a folder whose `<short name>\` has the files a game's write
folder starts with, such as a cabinet's number set in a test menu. A file already in the write folder is
never replaced.

### Network outputs

`[Outputs] OUTPUTS_NETWORK = true`, or the menu's "Sorties réseau" page, sends the lamps and the drive board's
commands to BackForceFeeder or MAMEHooker, with MAME's protocol: TCP port 8000 (`OUTPUTS_NETWORK_PORT`),
announced on UDP 8001 (`OUTPUTS_NETWORK_UDP_PORT`). The lamps that are known
have a name (`LampStart`, `LampView1`, `LampBrake`...), sent beside what was sent before: their number
(`lamp5`) and the whole byte (`RawLamps`), or the game's own value. The menu's page lists the values the running game sends;
[GAMES.md](GAMES.md) gives them for each game.

`OUTPUTS_MODE = WINDOWS` (the list under the menu's box) sends the same values
instead as MAME's Windows version does, for older tools that read only those (MAMEHooker...), as linuxloader's
Windows version does: a hidden `MAMEOutput` window, `MAMEOutputStart`/`MAMEOutputStop` broadcast, each value by
`MAMEOutputUpdateState` to the tools registered (`MAMEOutputRegister`), its name by `MAMEOutputGetIDString`
(`WM_COPYDATA`, id 0 the game's short name). One or the other: `NETWORK` (the default) or `WINDOWS`. Changed in the
menu, the outputs start again the new way at once and the choice is saved.

### Languages

The picker and the menu are in French or English: `[Launcher] LANGUAGE` is `AUTO` (Windows' language), `fr` or
`en`. The picker's list and the menu's "À propos" page change it too.

To add a language, `python scripts/lang_update.py --new de "Deutsch"` makes `lang/de.po`: translate it with
[Poedit](https://poedit.net) and put it in the `lang` folder beside the launcher. After a change of texts in
the code, `python scripts/lang_update.py` updates the catalogues and `--check` tells what is left to
translate.

### When something goes wrong

- **The log**: `windowsloader.log`, beside the launcher or in the write folder, made anew at each start; the
  one before is `windowsloader.old.log`. `[Launcher] LOG = false` turns it off. Join it to a bug report.
- **A crash while the game starts**: `--debug`, or `[Launcher] DEBUG = true`, also writes
  `windowsloader.debug.log` (the DLLs loaded, the errors, where it crashed) and a minidump,
  `windowsloader.crash.dmp`.
- **The sound volume**: a game cannot change Windows' general volume, only its own in Windows' mixer. Look
  there when a game is too quiet, and in its test menu.

## Build

Visual Studio 2022 or 2026 with the C++ workload, CMake 3.21+ and vcpkg (the one bundled with Visual Studio
works). From a VS Developer Prompt, or with `VCPKG_ROOT` pointing to vcpkg:

```
cmake --preset msvc-x86
cmake --build --preset msvc-x86-release
cmake --preset msvc-x64
cmake --build --preset msvc-x64-release
```

Both are needed, everything lands in `bin/Release`: a 32-bit game runs with `windowsloader.exe` and
`windowsloader32.dll`, a 64-bit one with `windowsloader64.exe` and `windowsloader64.dll`. Each launcher hands
a game of the other kind to its sibling.

The version is `<version>-<the build's day>-njz3`; `-DWL_BUILD_NUMBER=<n>` adds a release's number of the day.
How a release is made, and the development principles, are in [NOTES.md](NOTES.md).

## License

GPL v3 (see `LICENSE`), by Benjamin Maurin - njz3. Code taken from other projects (MAME,
linuxloader, sm2-emu, Flycast, segatools) stays under its own license and names its origin.
Outside contributions belong to their respective authors, and are published under the same license as the
project.

MinHook (`src/minhook`) is under the BSD 2-clause license of its author, Tsuda Kageyu. Dear ImGui
(`src/imgui`, version 1.92.0, taken unchanged from sm2-emu, with its Direct3D 9, Direct3D 10,
Direct3D 11 and Win32 backends) is under the MIT license of Omar Cornut. d3d8to9 (`src/d3d8to9`, from
https://github.com/crosire/d3d8to9 at commit 255338f, its entry point changed for windowsloader) is
under the BSD 2-clause license of Patrick Mours (`src/d3d8to9/LICENSE.md`): Direct3D 8 games are
played on Direct3D 9. Sega Rally 3's cameras are reimplemented from SR3CamLab's findings and profiles (MIT
license, Copyright (c) 2026 Ninja Dynamics).

## Thanks

To the arcade community, for its research, its tests and its help, and in particular to the Discord servers
of Arcade Community and of BackForceFeeder.
