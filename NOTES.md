# windowsloader: development notes

How windowsloader is developed, how it is built, what is left to do and the known bugs. What works, game by
game, is in [GAMES.md](GAMES.md); how to use it, in [README.md](README.md). The detailed journal kept until
16/12/2026 is in this file's git history.

## Principles

### Fix the cause

- Find why it fails before changing the code: the game's log, a debugger, the disassembly.
- Never hide a crash, an error box or a frozen game: correct the emulation instead.
- Say what is proven and what is only suspected. A fault that cannot be reproduced gets no blind fix.
- A patch of a game's code applies only to the known version, once the bytes in place are checked.

### Test

- Try every change in the game it is for, not only at compile time. When the game is missing, write a
  small program that makes the same calls.
- Build and test in 32 and 64 bits, without warnings.
- A change in shared code (display, controls, sound, files, network) is also tried on other games, of
  other platforms.
- What depends on hardware (wheel, force feedback, graphics card, link) is confirmed on a real cabinet.
  A link is confirmed with two.
- Write down what was not tested.

### Compare A/B whenever possible

- Run the version before and the version after in the same conditions: same machine, same settings,
  same sequence of keys.
- Change one thing at a time.
- Compare measurements: log lines, frames per second, captures, values sent to the wheel.
- Repeat the runs, and swap their order, when the fault does not happen every time.

### Support every screen, modern or CRT

- Modern screens: Full HD and above, 16:9 and the other wide formats.
- CRT screens in low 4:3 resolutions: 320x240, 512x384, 640x480.
- CRT super-resolutions, very wide modes that the screen shows in 4:3: 1024x384, 1280x240, 1920x240. The
  picture's shape comes from the screen's, not from the number of pixels.
- The game, the picker and the Tab menu must all stay whole and readable at each of these sizes.
- A change in the display is tried on at least one size of each kind.

### Document

- README.md: the options and how to use them. GAMES.md: one sheet per game. This file: the
  principles, the build and the roadmap.
- Comments in the code give the reason and the rule, not the story of the tests.
- A text shown to the user is marked `wl_tr` or `WL_N`, then translated in `lang/en.po`.
- A commit message says what changes for the user and why.

### Name the outputs

The same names as linuxloader's, so that BackForceFeeder finds them everywhere:

- `Lamp` + the use, in CamelCase: `LampStart`, `LampView1`, `LampBoost`, `LampBrake`. `LampStart`, `LampView1` to
  `LampView4` and `LampLeader` are Supermodel's names, not MAME's (`Start_lamp`); the others follow their style.
- The same use has the same name in every game: the nitro's lamp is `LampBoost`.
- Then the place, the colour or the number: `LampRingTop`, `LampSideRed`, `LampView2`. `L` and `R` for a side of the
  cabinet: `LampDriverL`; a direction button's is `LampLeft`, `LampRight`. A single view button's is `LampView1`.
  `LampLeader` is either of the driver's lamps.
- What is not a lamp has no `Lamp`: `CoinMeter`.
- `RawLamps` and `lampN` stay sent beside the names, unchanged: settings rely on them. A name once released does not
  change either.
- The value is 0 or 1; the brightness, where the game gives it, goes apart (`brightStart`), 0 to 255. The
  lamp is 1 from half of it on, so that a fading one flashes (the same in linuxloader). A lamp only
  seen lit under half is 1 at any brightness (SuperCars' `LampLeader`).
- Name only what is known, from the game's output test or its code. Without a known use: the label of the game's test
  (`LampRed1`), or `LampCabinet1` for a lamp of the cabinet. The rest stays `lampN`.
- Taken in linuxloader, to use again for the same uses: `LampHead`, `LampKeypad`, `LampSeat`, `LampUp`, `LampDown`,
  `LampLeft`, `LampRight`, `LampRed1` and `2`, `LampBlue1` and `2`, `LampSpeakerRed`, `Green` and `Blue`, `LampTailA`
  and `B`, `LampTailpipe` (`White`, `Blue`), `LampIntrude`, `LampCabinet1` and `2`, `LampRing1` to `4`, `Lamp3D`,
  `LampTunes`, `LampTopSpeaker`, `LampDashRed`, `Orange` and `Blue`, `LampTopRed`, `White` and `Blue`.
- A lamp gets its name with `wl_outputs_lamp_outputs` (`outputs.h`), one that has a brightness with
  `wl_outputs_declare_value` (as Super Bikes 2's); list the names in the game's sheet in GAMES.md.

### Have the code reviewed before each commit

- A separate session, which did not write the code, reads the whole diff. It is given the diff and the
  goal, not the author's conclusions.
- It looks for errors, regressions on other games, missing bounds checks and comments that are wrong.
- Each remark is fixed or answered, and the tests concerned are run again, before the commit.

## Build

Visual Studio 2022 or 2026 with the C++ workload, CMake 3.21 or later, and vcpkg (the one bundled with
Visual Studio works). From a Visual Studio Developer Prompt, or with `VCPKG_ROOT` pointing to vcpkg:

```
cmake --preset msvc-x86
cmake --build --preset msvc-x86-release
cmake --preset msvc-x64
cmake --build --preset msvc-x64-release
```

Both presets are needed, since the DLL has the bitness of the game. Everything lands in `bin/Release`.
More in [README.md](README.md), "Build".

### Make a release

1. `python scripts/lang_update.py`, then `python scripts/lang_update.py --check`: no text may be left
   without a translation.
2. Configure both presets with the archive's number of the day, `-DWL_BUILD_NUMBER=<n>` (the highest
   one of that day plus one), then build both.
3. Put in the archive the five programs of `bin/Release` (`windowsloader.exe`, `windowsloader64.exe`,
   `windowsloader32.dll`, `windowsloader64.dll`, `wl_avsboot.exe`), `lang/en.po`,
   `lang/windowsloader.pot`, `README.md`, `GAMES.md`, `LICENSE` and `RELEASE.txt` (what is new, what was not
   tested). Its name: `windowsloader-<version>-<yyyymmdd>-<n>-njz3-windows.zip`.
4. Unpack it elsewhere, compare it with the source files, and run `--list-games` with both launchers.
   `python scripts/check_paths.py <archive>` must find no path of the building computer: SDL's asserts
   had some until `cmake/triplets` (releases up to 20261219-6).
5. Note its size and SHA-256.
6. Configure both presets again with `-DWL_BUILD_NUMBER=`, so that later builds do not take the
   release's number.

## Roadmap

### Next release

- Build and test the whole code with the real Sega card reader (pull request #10), and tell the users
  what it changes for existing profiles.
- Ship the completed English translation.

### To fix first

- The menu's texts that are out of date (see Shared code).

### To check next

- D1GP Arcade, Valve Limit R, Wasteland Racers: the link without DirectPlay's NAT helper.
- D1GP, Valve Limit R and Wasteland Racers: a cabinet quitting a linked race. DirectPlay's session is closed at the
  end only if their objects are peers, as in Wacky Races and Chase H.Q. 2 (checked), which is not known.
- Mario Kart DX 1.18 and Initial D 6 to 8: a linked race played to its end.
- Initial D and SWDC without a server: a whole race.
- The picker, the Tab menu and the games at 320x240.
- AMD graphics cards.
- `[Outputs] OUTPUTS_MODE = WINDOWS`, MAME's Windows outputs: MAMEHooker with real lamps, and the menu's list clicked in game.

### To finish

- Raw Thrills games: the Tab menu, seen over Batman only; the lamps of the games other than The Fast and the
  Furious, Drift, SuperCars and Super Bikes 2; SuperCars' LED display (tachometer, speedometer: its serial
  LedDisplay, 48 bytes at 0x4790628) not exported.
- The lamps' names (`LampStart`...): which lamp is which, to read in the test menus of Initial D THE
  ARCADE and Storm Racer G (two round lamps at the panel's left; `lamp5`, which its test picture does not show: to see
  on a real cabinet): their number only until then. Thrill Drive 4's test menu names no other lamp than START.
- A controller refused as the game starts (another program holds it) is not asked for again: no wheel until a
  controller is plugged in or out, or the game is started again.
- No wheel and no buttons for a whole game, seen once: Let's Go Safari, started 5 s after a game of it, with another
  program feeding vJoy. windowsloader's opening of vJoy never came back; the game itself opens no controller. DirectInput
  waits for itself when a controller reports while it is opened: reproduced with a test program, never since the
  correction (src/hook/dinputhook.cpp). To check on real starts.
- Initial D 6: a setting given by `--set` is lost when the game starts its test mode's program again.
- After Initial D Zero (1.31 and 2.30), the next game may have no wheel and no buttons (Windows 10 17763, vJoy, seen again
  and again): DirectInput refuses vJoy (`Acquire` 0x80070005) to it and to any 32-bit program tried, with nothing of
  Initial D Zero left open, until a 64-bit program takes it in exclusive mode and gives it back. No other program holds
  it: two may have it at once when all is well. The game and its server box no longer open the PC's controllers (hidden
  since): to check that the next game has its wheel. If not: the 64-bit take and release done by windowsloader.
- Initial D Zero: the game may crash as Test opens its menu, 4 times in 12: 2.30 at +0xec48cd (from +0xe6a40b, a working
  thread; 3 times, from the demo race and from the title screen), 1.31 at `MSVCR110.dll+0x3c3b9` (from +0xd8a101; once).
  Cause not known. 2.30's ranking job (`cRankingUpdater: ALLNet-TenBest`) has started less than 0.15 s before, in an opening
  that works too.
- Initial D Zero: a press of Test, up or down counted twice in the test menu (OUTPUT TEST closed as it opened): the game
  read the PC's keyboard and controllers next to the JVS board; with Test on a key it does not read, each press counts
  once. Both hidden from it and from its server box since, as from Initial D 6 to 8: to check in the game.
- Initial D 8: its OUTPUT TEST's LED (colours) is not sent.
- Initial D Zero: no lamp came out: amdaemon's JVS board kept them, and the LED board's were not declared. Sent since: to
  check, and to name from the OUTPUT TEST (START, VIEW CHANGE, UP, DOWN, RIGHT, LEFT, and its LEDs).
- Global VR games: the cabinet's menu and more than one race per start.
- Thrill Drive 4: its link.

## Known bugs and open points

State on 16/12/2026. "Seen once": not reproduced since. "(to confirm)": the point comes from an old note and
may be settled. Remove a line when it is settled, and correct the game's sheet in GAMES.md.

### Shared code

Bugs:

- `LINK = AUTO` does nothing for Daytona Championship USA, whose module reads `LINK` itself.
- `LINK` is missing from the options page of several games that take it: Daytona, Ford Racing, GRID, Showdown,
  Storm Racer G, Storm Rider, Crazy Ride, Crazy Speed, Mario Kart DX 1.05 and 1.06, the Raw Thrills games but
  Dirty Drivin'. Battle Gear 4 (first edition) and Wasteland Racers have no options page, so no `CABINET`.
- The default `controls.ini`'s comments give GRID and Showdown buttons that these games do not have, and name
  only Batman for `P1_Card`. Help texts say `P1_Card` puts the card for Initial D, which reads Insert only.
- The `CABINET` help of Sega Racing Classic and Sonic still asks for test menu settings that the link now makes.

Not checked:

- Links with more than two real cabinets.
- `LINK = AUTO` on cabinets, for most games.
- The real Sega card reader as a whole, and unplugging a reader during a game.
- Serial passthrough with a real I/O or wheel board.
- At a real wheel: the direction of the force in the games whose sheet says so; the strength of the servoboard's
  effects; the direction of DirectInput effects other than springs.
- The wheel's replugging and the change of `FFB_DEVICE` from the menu.
- The emulated mouse on a PC without a mouse with a 64-bit game. Raw input and DirectInput 7 are not covered.
- `VIRTUAL_DISPLAY` with GRID and Showdown; BORDERLESS with a game that has a menu bar.
- Sound at 192 kHz. XAudio2 2.8 and 2.9 are not handled.
- The write folder with a game that copies, hides or removes files there.
- The order of the LEDs' colours for Crazy Ride.

From the code review of 19/12/2026, none seen in a game yet:

- After F11, the window stays on top or not depending on how it was before.
- A game that changes its current folder leaves the write folder's redirection for its relative paths.
- Initial D 6 to 8's link: a PC of the link that is off may end the reception (no `SIO_UDP_CONNRESET` on those sockets).
- Wangan Midnight 6: the serial number of the second cabinet and more against the one its authentication answers.
- `VIRTUAL_DISPLAY` with Direct3D 9Ex, whose modes are asked by another function.
- `LINK = AUTO` starts Winsock while the DLL is being loaded.
- The window menu's Minimize is left out with Close.

Not done:

- Damper and friction: not played in some games.
- The minor points of the code audit of 27/11 (about 100). The priority and medium ones are fixed.
- Temporary copies when the write folder is refused: only the Wangan games say which files they need.
- The wheel's effects remain when the game's process is killed.

Limits:

- Direct3D 9 and 11 need an unlocked, connected Windows session: otherwise no device, or no display output.
- DirectPlay refuses 127.x addresses: the links of Wacky Races, Chase H.Q. 2, D1GP, Valve Limit R and Wasteland
  Racers need two PCs. Sega Rally 3 and Dirty Drivin' refuse a second copy on one PC.
- `PRESENT = DIRECT`: no barrel curvature; with Direct3D 11 no crop either.
- A file copied once to the write folder hides later changes of the original.
- What a game's DLL does while it is being loaded escapes the redirections (src/hook). Removing that guard made
  Crazy Speed stop.
- A game that pauses on the loss of the focus other than by WM_ACTIVATEAPP is not kept running.
- A cabinet's reboot restarts the game three times at most.
- d3d8to9: `GetVertexShaderDeclaration` is not implemented.

To decide:

- The window's X, or a front end that closes the window: left out so that a race is never quit, except Alt+F4. The code
  that ends 1.5 s later a game which ignores the request is therefore never reached for them: to remove, or the request
  to accept.
- Windows Defender's false alarms, caused by the way the game is started: report them to Microsoft, or sign
  the programs.
- Licences: check upstream's before copying code of segatools, MAME, Flycast or linuxloader.

### Sega

- **Sega Rally 3**
  - Bug: about one time in four, a cabinet goes to the car choice without waiting for the other. Cause unknown.
  - Bug: with Revo's Safari, wires are drawn stretched across the picture.
  - Bug: a wheel notch in the first 1.2 s of the environments page may be lost.
  - Revo's Alpine 2 takes 1701 of the game's 2048 objects, a table without a check, not changed: the log says when
    it is nearly full. Not checked: Revo's Tropical A and Arctic B championships.
  - Not checked: Revo championships from one stage to the next, their results, and Safari's time limits, perhaps
    too short. `CHASE_CAM` and `HIDDEN_CAMERAS` linked or in a championship.
  - Not done: Revo's tracks in Classic Race.
- **Daytona Championship USA**
  - Bug: New Season Edition, linked: a user's second player saw only the wheels of the first one's car. Not
    reproduced. Lead: different files on the two PCs, or `shader_cache.bin`.
  - To fix: the wheel's calibration; the New Season Edition's display.
  - Not checked: the simulated drive board at a wheel; `VSYNC = ON` against the jumps in borderless.
  - Limit: no test menu; it crashes at the start without any screen.
- **Sega Racing Classic**
  - Limit: on an empty save, the first setting of GAME ASSIGNMENTS is lost; set it twice. A first press on
    Service may be lost too.
- **Ford Racing Full Blown**
  - Limit: the service menu needs the cabinet's iButton key; the force swings at full throttle (the game's own);
    no recovery from a lost Direct3D device.
- **GRID, DiRT Showdown**
  - Showdown: a user's crash at launch; `AttractMusic` above 3 in `ShellData.ini` gives one (seen with 20): corrected, checked.
  - Not checked: GRID's force at a real wheel since Showdown's changes; Showdown's derby mode.
  - Limit: no service menu, it needs the shell's dongle.
- **Sonic & Sega All-Stars Racing**
  - Bug: a user's Fanatec wheel loses the force feedback after about 30 s. Cause unknown.
  - Seen once with `LINK=AUTO`: "NETWORK FAILURE" on the second PC, about a minute after the first one had left a race
    and come back. Not seen in the two tests after it, the race between two PCs ran. Cause unknown.
  - Not checked: the force with `FFB_FULL` and `FFB_GAIN`; weak in the test program without them.
  - Test opens `gametest.exe` and its EXIT the game again: checked, K.O. Drive and Let's Go Safari too.
- **K.O. Drive**
  - Not checked: the force with `FFB_FULL` and `FFB_GAIN`; weak in the test program without them.
  - Not checked: its title video on an Intel HD 4600, where the game stopped with an access violation (its copy of
    the video's colour planes went past their textures; corrected).
  - Limit: the 1080P program keeps its 2D screens in a corner; use the original one.
- **Initial D 6, 7, 8**
  - Bug: 7: CLEAN STOCKER and CLEAN ROLLER never end; View Change leaves them. It once went to the test menu by
    itself after that.
  - Not checked: an in-store battle to its end; `FREE_PLAY` in 7; the display modes and the Tab menu in 7 and 8.
  - Not done: battles between pairs and tag battles need a fuller server box than ArcServer's.
- **Initial D Zero**
  - Bug: 1.31 with a server shows "ERROR 8008" (the ALL.Net router), then goes on. Not without a server.
  - Test validates a line of GAME TEST MODE with a short press (250 ms seen), in both versions.
  - Bug: 1.31: "ERROR 8304" may show once when an earlier save is there; the game starts again by itself.
  - Not checked: 1.31's in-store battle.
- **Initial D THE ARCADE**
  - Not checked: on a cabinet, and linked.
- **Sega World Drivers Championship**
  - Not done: the OUTPUT TEST's RIGHT CENTER, RIGHT DOWN, SEAT LEFT and SEAT RIGHT LEDs, which light none of the
    nine LEDs sent (the log says which LED past them is lit).
  - Not done: the matching server, so no network race; the LEDs' blinking and fading.
  - Limit: the wheel's buttons do nothing with `CABINET = MINI`.
- **Storm Racer G**
  - Not checked: the service menu's titles: Motion Testing opens the steering's page (its calibration pushes the wheel
    by steps), Auto Play Testing the pedals'. The game's doing or windowsloader's: not known.
  - Not checked: the wheel's calibration, the force at a wheel.
  - Limit: black videos without the `wmv9vcm` codec.

### Namco

- **Mario Kart DX**
  - Bug: 1.10: "E05-11 ERROR DEVICE" in the test menu, without effect. 1.18: an error box seen once at 640x480.
  - Not checked: the sign's and the under lamp's LEDs of 1.06 on a cabinet (sent since; right on a PC in 1.06.35).
  - Not checked: 1.06 (USA) at all; the link, the real camera and the card reader of 1.05 and 1.06; `TEXTURES` on
    1.05, 1.10 and AMD; what 1.18 does online.
  - Not done: hiding 1.18's red banner about the network.
  - Limit: 1.10 and 1.18 do not link together; a setting saved while linked keeps the link's PCB-ID.
- **Wangan Midnight Maximum Tune 5, 5 DX+, 6**
  - Bug: 6: the check of the game server never ends and is skipped; what works online is not known.
  - Bug: 6: error E0505 with one old save, and a crash while listing a USB device that refuses to answer (to
    confirm).
  - Not done: the cards of 5 and 5 DX+, the camera, the coin mode.

### Taito

- **Battle Gear 4, Tuned, Pro**
  - Bug: a 404 answer from the NESYS server crashes the game (to confirm). A user could not choose the manual
    gearbox with NESYS on.
  - Not checked: the real NESYS server; the clutch with a real pedal; Pro's lever in a race (its MOTOR TEST, which
    drives the lever's gate and not the wheel, works).
  - Limit: the first start after a change of `CABINET` closes the game once. Tuned and the first edition do not
    link together.
- **D1GP Arcade**
  - Corrected, to be felt at a wheel: its shocks were played without their envelope nor their start delay (the six of
    `crash1` in data/game.ifr fell at once, over the full force), and against DirectInput's direction. `FFB_DIRECT` sends
    the effects to the wheel instead. Checked in the game with a simulated wheel: the alignment at the start turns
    it to the left, then to the right, as data/steer_align.ifr has it; no force left at the end.
  - Not checked: the shocks' side and fading in a race (hidden by the vibrations in the measure); `FFB_DIRECT`
    unticked and ticked again in a race.
  - To decide: the effects' angles are within 30 degrees of the Y axis. Only their side is kept, not the share of the
    force along the wheel's axis (about a third): whether the cabinet's wheel took that share is not known.
  - Not done: the card reader and the card dispenser.
- **Valve Limit R**
  - Bug: a crash seen once at the first video, after a lost Direct3D device, which the game does not survive.
  - Not checked: the steering's direction in a race since it was turned the right way round; the strength of its
    force feedback.
- **Wacky Races**
  - Not checked: the wheel's calibration in the test menu; a coin's credit; what the OUTPUT CHECK's SEAT 1 to 6 send.

### Konami

- **GTI Club**
  - Bug: a user finds the opponents too fast and going through walls. Nothing found in windowsloader.
  - Not checked: the lamps since they are read in the game's memory (none was sent before, in LAMP CHECK nor in a
    race: the game skips them without its board).
  - Not done: the coins. XACT must be registered on the PC.
  - Not checked: `WIDTH` and `HEIGHT`, the wheel's calibration.
- **Thrill Drive 4**
  - Bug: on one cabinet the car and the timer freeze in the race while the picture and the sound go on. No thread
    is blocked; the game's tasks stop. Lead: the car's field at 0x808114 + n x 0x180.
  - Bug: the test menu answered after about 10 s on a cabinet (to confirm).
  - Not done: the link; the export version (F04:E:A:A).
- **Road Fighters 3D**
  - Not checked: the Tab menu, the whole service menu.
  - Corrected (12 starts of 12 good on cabinets): a black screen at the start, once in two with vJoy: the game opened vJoy exclusively while
    windowsloader opened it, each waiting for the other inside DirectInput. The PC's controllers are hidden from the game since.
  - Corrected, checked in a race: the wheel's force was full one way or the other as soon as the wheel left the centre, its
    torque read with the wrong zero. A wheel left free swings (1.6 Hz): the game asks for no damping, the wheel's own does it.
  - Not played: the vibration the game asks its wheel for.

### Raw Thrills

- **The Fast and the Furious**
  - Bug: black bands on the grass and the road on one PC with an Intel GPU. Perhaps settled by the correction
    made for Intel since (to confirm).
  - Not checked: a race of four.
- **Drift**
  - Bug: a crash at its start, seen once: `sdaemon.exe+0x637c3`, while it draws its loading screen. Cause not
    found: the log of that start is missing.
  - To confirm on a real wheel: the calibration of the 3.03 copy (`8DB683D1`), which crashed at
    `sdaemon.exe+0x57292`. The game's own bug: its steering gives no min byte (NULL) to `+0x457240`; the hook
    gives one.
  - Not checked: the `8467C744` copy against `8DB683D1`. `scripts/pe_pages.py` on each copy, then `--diff`, gives
    the pages where they differ.
  - Not supported: Drift 3.09 (`sdaemon.exe` CRC-32 `CD0B374B`, built 2019, with a `gun.exe` boot shell).
    Its program is wrapped in a Sentinel LDK envelope (sections `.AKS1`/`.AKS2`, encrypted on disk), reads a
    WinUSB I/O board and drives the wheel motor without PortTalk; its data files are those of 3.03. A port
    needs the envelope passed at run time, every address found again and the WinUSB board emulated.
  - Not supported: the program's `-6speed` switch (6 gears), not used by the cabinet.
- **Super Bikes**
  - Bug: a crash seen once while a track loads, `sdaemon.exe+0x74391`, the route object being absent. Next:
    Start at different moments of the loading, then without the second Start.
- **Super Bikes 2**
  - Not checked: the lamps on a cabinet; two of them never lit in the light test.
- **SnoCross**
  - Bug: a crash in Windows' heap seen once in a link.
- **Dirty Drivin'**
  - To check: the brake in a linked race (good alone on a cabinet, as the race's start without the push to the left).
  - Vibrations: on a direct drive wheel, 50 % is enough (`FFB_RUMBLE`); those felt in the air are the game's own, its
    Air Engine Rumble. The direction is right on a mirrored track, and in the service menu's wheel test after one.
  - The picture's size when started from a front end: 680x384 instead of 1360x768 most times up to 20261220-3. The front
    end came back in front for a moment, CreateDevice answered "device lost" and the game fell back to its window's
    size; the device is asked again since: 1360x768 in ten starts out of ten on a cabinet, eight of them refused once.
    To check: another Direct3D 9 game, all of them go through it.
  - Limit: CRANK FORWARD only comes from the cabinet's own board.
- **Batman**
  - Corrected, confirmed by the user who saw it: the picture in the top left corner, on a screen without
    1360x768 among its modes. The mode windowsloader adds was the last of the list; the game takes the first wider
    one before it. It was not added at all with `VIRTUAL_DISPLAY` at the screen's own size or `OFF`: now always.
    The user's test: 20261219-5 with `VIRTUAL_DISPLAY = 1360x768`.
- **All**
  - Not checked: the restart after a reboot asked by the game (Cars: Test in its test menu): the game
    is now ended with TerminateProcess, ExitProcess having left an access violation and a process that stayed.
  - Not done: the volume buttons are kept to the service menu in five games only (Dirty Drivin', The Fast and the
    Furious, Drift, Super Bikes and Super Bikes 2).
  - Not checked: the card profiles on a cabinet; `FIRST_GEAR` (The Fast and the Furious, Drift, SuperCars) in a
    race played by hand.
  - Limit: Drift, SuperCars and Super Bikes 2 run at 47 to 58 frames/s in 1920x1080 on a Core i5-4590.
- **The Fast and the Furious, Drift, SuperCars**
  - To tune on a real wheel: the physics force feedback (`FFB_PHYSICS`).
  - Not checked on a cabinet: The Fast and the Furious' and Drift's Start and Tunes lamps one by one (seen
    with All On only); SuperCars' `LampLeader` while leading a race.
  - Wide screen, not checked: The Fast and the Furious' tour results after a won race (S.F. Tour); SuperCars'
    demo race.
  - Wide screen, limit: The Fast and the Furious' results zoom in wide for about a second; SuperCars at a
    larger size draws one screen (its triple screen width, 4080, not kept).

### Other makers

- **Crazy Ride**
  - To fix: the picture of its attract mode.
  - Not checked: the meaning of its motor commands, guessed.
  - Not done: the players' camera ("Camera Error").
- **Crazy Speed Arcade**
  - Bug: the camera during the race is wrong; what is wrong has still to be described.
  - Bug: a crash before the first picture, seen once.
  - Limit: 48 to 58 frames/s in 1920x1080 on a Core i5-4590.
- **Storm Rider**
  - Not checked: a real handlebar in a race since the board's empty memory gets a calibration (right on a PC, and on
    a cabinet with the same values written by hand and vJoy: left, right, straight on and the top speed).
  - Bug: with `PRESENT = GDI` the loading of a race hangs; use `DIRECT`.
  - Limit: no force feedback.
- **Wasteland Racers 2071**
  - Not checked: the lamps.
  - Limit: the calibration in the maintenance menu is refused and closes the game.
- **Frenzy Express**
  - Not checked: on an Intel HD 4600, whose driver no longer has GL_EXT_vertex_array's functions: the game called them
    unchecked and crashed 31 s after its start. Given in their place since (the same crash with them taken away on a PC,
    then the same pictures as with the driver's).
  - Not checked: a real handlebar and the lamps.
  - Limit: FREE PLAY is saved only when the test menu is left by GAME MODE.
- **NASCAR, Need for Speed Underground**
  - Not checked: the end of a NASCAR race, a race finished in time in Need for Speed (its end with the time run out
    is), the wheel's direction.
  - Not done: the cabinet's menu, its database and its coins; the choice of track and car in Need for Speed.
  - Limit: NASCAR's fantasy tracks are refused by the race started alone.
- **Need for Speed Heat Takedown**
  - Not checked: a game played by hand on a cabinet (races there with the wheel simulated); the strength and the
    direction of the forces on a wheel (`steering_forces`, estimates); the end of a race; the sound, whose mix is low
    (made for the cabinet's amplifier).
  - Not done: the link (Photon, whose server program is not in the copy) and the players' camera.
  - Freezes of about 350 ms in some races on a cabinet, not explained: in the two measured, no shader made nor
    garbage collection of Mono's, no file opened just before. None in the last four races: `[Display] FRAME_STATS` =
    true logs where the game's threads are during the next one. The first race after the PC starts also freezes for
    up to 1.8 s, its files read from the disk; read once before, it no longer does.
  - The frame rate on a cabinet's PC: 14 to 48 in a race in 1920x1080, 27 to 57 in 1280x720. If it is too short, a
    lower resolution for the 3D picture alone (HDRP's dynamic resolution, as openarcadeloader does) keeps the texts sharp.

### Games asked for, not started

They need a copy of the game: Wangan Midnight Maximum Tune 6R and 6RR; Chase Chase Jokers; Mighty Moto; Big Foot
Crush; Need for Speed GT and Carbon; Twisted; Redline Rampage; Hot Wheels (King of the Road and
Victory Lap); Re-Volt; Sega Rally 2; Arctic Thunder and Ultimate Arctic Thunder; Hydro Thunder; Offroad Thunder;
Pop Moto; Senninha GP; Extreme Off Road; Radikal Bikers; Ballistics; Photo Finish Racing; Super Alpine Racer;
X-Games Snowboarder.
