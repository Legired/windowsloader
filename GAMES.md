# Supported games

The games windowsloader runs, then one sheet per game: its own options, its controls, its force feedback and
its links. The programs, their versions and their CRC-32 are in [README.md](README.md), with the options
common to all games; the open points and known bugs are in [NOTES.md](NOTES.md).

## Reading the sheets

- **State**: "plays": whole games played; "with reservations": something is missing or unchecked, said in the
  sheet; "in progress": the race alone.
- **Own options** are in the game's section of `windowsloader.ini`, `[Game.<name>]`; the settings menu (Tab)
  and the picker show most of them. `LINK` is not shown for every game: then write it in the file.
- **Controls**: each key belongs to `controls.ini`. `P1_Steer` also takes `P1_Steer_Left` and
  `P1_Steer_Right`, a pedal `<key>_Digital`, for a keyboard.
- **Native resolution**: the size the game draws at on its original cabinet, read in its program, its settings
  or its picture. "To confirm": the copies at hand do not settle it.
- **Force feedback**, in the table, says where it comes from: *game's torque* (the game computes the force),
  *Sega servoboard* and *drive board, simulated* (the cabinet's board is emulated), *position servo* (the game
  holds the wheel in a position) or *DirectInput effects*; *physics*: effects worked out from the car's
  physics added, an option of the game's. The general settings are in README.md.
- **Local link**: the most cabinets `LINK` takes. Links were checked with two real cabinets, unless the sheet
  says otherwise.
- **Link settings**, for all games: the same `LINK = address,address` line on every PC, cabinet 1 first,
  or `LINK = AUTO` where the sheet allows it. `OFF` or empty: alone.
- **Lamps and outputs**: the names sent on the network (README.md). A lamp that is known has a name, the same
  from game to game: `LampStart`, `LampView1` (the only view button's too) to `LampView4`, `LampLeader`,
  `LampBrake`, `LampBoost`... 0 or 1. It comes beside its number, `lamp<n>`, and the whole byte, `RawLamps`,
  or beside the game's own value (such as `start_lamp`): nothing to change in a setup that reads those. A lamp not known yet has its number only.
- **Server**: what a server on the Internet or on the local network brings. No server address is set by
  default.

## The games

| Game | `--game` | Platform | Native resolution | State | Force feedback | Local link | Server |
|---|---|---|---|---|---|---|---|
| [Sega Rally 3 (and Revo's tracks)](#sega-rally-3-segarally3) | `segarally3` | Europa-R, 2008 | 1280x720 (to confirm) | plays | game's torque | 4 | — |
| [Sega Racing Classic](#sega-racing-classic-src) | `src` | RingEdge, 2009 | 1280x720 | plays | drive board, simulated | 4 | — |
| [Daytona Championship USA](#daytona-championship-usa-daytona3-and-new-season-edition-daytona3nse) | `daytona3` | Sega PC, 2017 | 1920x1080 | plays | drive board, simulated, or game's torque | 8 | — |
| [Daytona Championship USA New Season Edition](#daytona-championship-usa-daytona3-and-new-season-edition-daytona3nse) | `daytona3nse` | Sega PC, 2019 | 1920x1080 | plays | as above | 8 | — |
| [Ford Racing Full Blown](#ford-racing-full-blown-fordracing) | `fordracing` | Sega PC, 2006 | 640x480 | plays | game's torque | 8 | — |
| [GRID](#grid-grid) | `grid` | Europa-R, 2008 | not known | plays | game's torque | 6 | — |
| [DiRT Showdown](#dirt-showdown-showdown) | `showdown` | Sega PC, 2015 | 1280x720 | plays | game's torque | 8 | — |
| [Sonic & Sega All-Stars Racing](#sonic--sega-all-stars-racing-ssasr) | `ssasr` | RingWide, 2011 | 1280x720 | plays | Sega servoboard | 8 | — |
| [K.O. Drive](#ko-drive-kodrive) | `kodrive` | RingWide, 2013 | 1024x600 | plays | Sega servoboard | 6 | — |
| [Let's Go Safari](#lets-go-safari-lgs) | `lgs` | RingWide, 2014 | 1280x720 | plays | vibration only | — | — |
| [Initial D Arcade Stage 6 AA](#initial-d-arcade-stage-6-aa-7-aax-and-8-infinity-initiald6-initiald7-initiald8) | `initiald6` | RingEdge, 2011 | 1360x768 | plays | Sega servoboard | 2 (in-store battle) | cards, battle |
| [Initial D Arcade Stage 7 AAX](#initial-d-arcade-stage-6-aa-7-aax-and-8-infinity-initiald6-initiald7-initiald8) | `initiald7` | RingEdge, 2012 | 1360x768 | plays | Sega servoboard | 2 (in-store battle) | cards, battle |
| [Initial D Arcade Stage 8 Infinity](#initial-d-arcade-stage-6-aa-7-aax-and-8-infinity-initiald6-initiald7-initiald8) | `initiald8` | RingEdge, 2014 | 1360x768 | plays | Sega servoboard | 2 (in-store battle) | cards, battle |
| [Initial D Arcade Stage Zero Ver.1.31, Ver.2](#initial-d-arcade-stage-zero-ver131-and-ver2-idz) | `idz` | Nu, 2017 | 1920x1080 (to confirm) | plays, with reservations | Sega servoboard | 2 (in-store battle) | cards |
| [Initial D THE ARCADE](#initial-d-the-arcade-idac) | `idac` | ALLS, 2021 | not known | to try | Sega motor board | 4, not checked | cards, matching |
| [Sega World Drivers Championship](#sega-world-drivers-championship-swdc) | `swdc` | ALLS | 1920x1080 (to confirm) | plays, with reservations | Sega servoboard | not checked | cards |
| [Storm Racer G](#storm-racer-g-srg) | `srg` | Sega PC | 1360x768 | plays, with reservations | position servo | 8 | — |
| [Mario Kart Arcade GP DX 1.10, 1.18](#mario-kart-arcade-gp-dx-mkdx) | `mkdx` | System ES3 | 1360x768 | plays | position servo and vibration | 4 | 1.18 only |
| [Mario Kart Arcade GP DX 1.05, 1.06, 1.06.35](#mario-kart-arcade-gp-dx-mkdx) | `mkdx` | System ES3 | 1360x768 | plays, with reservations (1.06 USA never tried) | position servo and vibration | 4, not checked | — |
| [Wangan Midnight Maximum Tune 5](#wangan-midnight-maximum-tune-5-5-dx-and-6-wmmt5-wmmt5dxp-wmmt6) | `wmmt5` | System ES3X, 2014 | not known | plays, with reservations | position servo and vibration | 4 | — |
| [Wangan Midnight Maximum Tune 5 DX+](#wangan-midnight-maximum-tune-5-5-dx-and-6-wmmt5-wmmt5dxp-wmmt6) | `wmmt5dxp` | System ES3X, 2016 | 1360x768 | plays, with reservations | position servo and vibration | 4 | — |
| [Wangan Midnight Maximum Tune 6](#wangan-midnight-maximum-tune-5-5-dx-and-6-wmmt5-wmmt5dxp-wmmt6) | `wmmt6` | System ES3X, 2018 | 1360x768 | plays, with reservations | position servo and vibration | 4 | see its sheet |
| [Battle Gear 4](#battle-gear-4-bg4eng) | `bg4eng` | Type X+, 2006 | 800x600 | plays | game's torque | 4 | — |
| [Battle Gear 4 Tuned, Pro](#battle-gear-4-tuned-bg4) | `bg4` | Type X+, 2007 | 800x600, Pro 1360x768 | plays | game's torque | 4 | NESYS, not checked |
| [Chase H.Q. 2](#chase-hq-2-chasehq2) | `chasehq2` | Type X2, 2007 | 800x600 | plays | game's torque | 2 | — |
| [D1GP Arcade](#d1gp-arcade-d1gp) | `d1gp` | Type X2, 2009 | 1360x768 | plays | DirectInput effects | 2 | — |
| [Valve Limit R](#valve-limit-r-vlimitr) | `vlimitr` | Type X, 2005 | 640x480 | plays | effects of the Taito steering board | 4 | — |
| [Wacky Races](#wacky-races-wacky) | `wacky` | Type X2 | 800x600 | plays, with reservations | game's torque | 4 | passwords kept |
| [GTI Club: Supermini Festa!](#gti-club-supermini-festa-gticlub3) | `gticlub3` | Konami PC, 2008 | 1360x768 | plays | game's torque | 8 | — |
| [Road Fighters 3D](#road-fighters-3d-rf3d) | `rf3d` | Konami PC, 2010 | 1920x1080 (to confirm) | plays | game's torque | 4 | — |
| [Thrill Drive 4: Crazy Streets](#thrill-drive-4-crazy-streets-td4) | `td4` | Konami PC, 2007 | 640x480 | plays | game's torque and vibration | — | — |
| [The Fast and the Furious](#the-fast-and-the-furious-fnf) | `fnf` | Raw Thrills PC, 2004 | 640x480 | plays | game's torque, physics | 8 | card profiles |
| [The Fast and the Furious Drift](#the-fast-and-the-furious-drift-fnfdrift) | `fnfdrift` | Raw Thrills PC, 2007 | 640x480 | plays | game's torque, physics | 8 | card profiles |
| [The Fast and the Furious Super Bikes](#the-fast-and-the-furious-super-bikes-fnfsb) | `fnfsb` | Raw Thrills PC, 2006 | 640x480 | plays | none | 8 | — |
| [The Fast and the Furious Super Bikes 2](#the-fast-and-the-furious-super-bikes-2-fnfsb2) | `fnfsb2` | Raw Thrills PC, 2010 | 1366x768 | plays | none | 8 | — |
| [The Fast and the Furious SuperCars](#the-fast-and-the-furious-supercars-fnfsc) | `fnfsc` | Raw Thrills PC, 2010 | 1360x768 | plays | game's torque, physics | 8 | card profiles |
| [Nicktoons Nitro Racing](#nicktoons-nitro-racing-nicktoons) | `nicktoons` | Raw Thrills PC, 2009 | 640x480 | plays | game's torque | 8 | — |
| [H2Overdrive](#h2overdrive-h2overdrive) | `h2overdrive` | Raw Thrills PC, 2009 | 1360x768 | plays | game's torque | 8 | — |
| [Dirty Drivin'](#dirty-drivin-dirtydrivin) | `dirtydrivin` | Raw Thrills PC, 2011 | 1360x768 | plays | game's torque | 8 | card profiles |
| [Cars](#cars-cars) | `cars` | Raw Thrills PC, 2012 | 1360x768 | plays | game's torque | 8 | — |
| [Batman](#batman-batman) | `batman` | Raw Thrills PC, 2013 | 1360x768 | plays | game's torque | 8 | card profiles |
| [Winter X Games SnoCross](#winter-x-games-snocross-snocross) | `snocross` | Raw Thrills PC, 2022 | 1366x768 | plays | game's torque | 8 | — |
| [Crazy Ride](#crazy-ride-crazyride) | `crazyride` | UNIS PC | 1920x1080 (to confirm) | plays | spring and shake | 8 | — |
| [Crazy Speed Arcade](#crazy-speed-arcade-crazyspeed) | `crazyspeed` | UNIS PC, 2010 | 1360x768 | plays | game's torque and vibration | 8 | — |
| [Storm Rider](#storm-rider-stormrider) | `stormrider` | Wahlap PC, 2013 | 1360x768 | plays | none | 4 | — |
| [Wasteland Racers 2071](#wasteland-racers-2071-wasteland) | `wasteland` | Trio Tech PC, 2006 | not known | plays | position servo | 8 | — |
| [Frenzy Express](#frenzy-express-frenzyexpress) | `frenzyexpress` | Uniana PC, 2001 | 640x480 | plays | game's torque | — | — |
| [NASCAR Team Racing, NASCAR Racing](#nascar-team-racing-nascar-racing-nascar) | `nascar` | Global VR PC, 2009 and 2007 | 1360x768 | in progress: the race alone | spring and sines | — | — |
| [Need for Speed Underground](#need-for-speed-underground-nfsu) | `nfsu` | Global VR PC, 2005 | 800x600 | in progress: the race alone | spring and sines | — | — |
| [Need for Speed Heat Takedown](#need-for-speed-heat-takedown-nfsheat) | `nfsheat` | Adrenaline PC, 2023 | 1920x1080 | plays, with reservations | spring, shake and shocks, made from the car's state | — | — |

## Sega

### Sega Rally 3 (`segarally3`)

Sega Europa-R, 2008, 32-bit, Direct3D 9, `Rally.exe` (known copy CRC-32 `9228B72E`). It plays: quick race
and championship, alone and with two cabinets linked, checked on real cabinets. It can also race Sega Rally
Revo's tracks (PC, same engine) from a folder of that game; linked Revo quick races were checked on two
cabinets, the Revo championships only in part.

**Native resolution**: 1280x720 according to Wikipedia, to confirm; the known copy is set to 1920x1080.

**Own options** (`[Game.segarally3]`):

| Option | Values (default) | What it does |
|---|---|---|
| `LINK` | text (empty) | Link between cabinets: `AUTO`, empty or `OFF` (alone), or the list of the cabinets' addresses, the same on each. |
| `CABINET` | 0 to 4 (0) | This cabinet's place in `LINK`; 0: found from the PC's address. Not used with `LINK = AUTO`. |
| `REVO_DIR` | folder (empty) | Folder of a full Sega Rally Revo (with `Main_release\tracks`), full or relative to `Rally`. Adds its tracks; empty: Sega Rally 3's only. |
| `CHASE_CAM` | `OFF`, `DAYTONA`, `CHASE`, `CHASE_FAR`, `DRONE` (`OFF`) | Profile of the camera behind the car: follows the car's path, with its own distance, height and field of view. Applied at once. |
| `HIDDEN_CAMERAS` | `true` / `false` (`false`) | Adds to the View Change cycle the far chase, cockpit, driver's seat and wheel cameras; their names are shown. Applied at once. |
| `FFB_DAMPER` | 0 to 100 % (25) | Damper played by the wheel itself, against its own speed; the game's force is unchanged. Applied at once. |
| `LINK_WAIT`, `LINK_NET` | ms (2500), address prefix (empty) | Outside the options page, for `LINK = AUTO`: the time it listens, the network card to use (`192.168.1`). |

`REVO_DIR`, `CHASE_CAM`, `HIDDEN_CAMERAS` and the coin input only work with the `Rally.exe` named above.
With `REVO_DIR`:

- Up to 24 tracks are added (tropical, canyon, alpine, lakeside, safari, arctic), read in place. Quick Race
  lists the environments, then the chosen environment's tracks, Sega Rally 3's own first.
- One four-stage championship is added per environment with four Revo tracks, two (A, B) with five. They are
  listed after the gearbox choice, and are off when linked.
- Time limits and sound events are those of the Sega Rally 3 track standing for the environment.
  Championship times that Desert does not have come from Canyon; checkpoints beyond the model's get the mean
  of its lap.

The game's render size follows `[Display] WIDTH` / `HEIGHT`.

**Controls**:

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0 to 255 or the calibration | Steers |
| Accelerator | `P1_Gas` | pedal, 0 to 255 or the calibration | Accelerates |
| Brake | `P1_Brake` | pedal, 0 to 255 or the calibration | Brakes, then reverses when held (automatic gearbox) |
| Start | `P1_Start` | button | Starts, confirms |
| ViewChange | `ViewChange` | button | Next camera |
| Handbrake | `Handbrake` | button | Handbrake |
| GearUp | `GearUp` | button | Gear up |
| GearDown | `GearDown` | button | Gear down |
| Coin | `P1_Coin` | button | Adds one credit to the game's own count (the board has no coin switch) |

Read from an emulated Sega Europa-R USB HID board (VID 1043, PID 0000, 15-byte reports, 24 switches). Its 19
other switches (`Bit5` to `Bit23`) have no key. The ranges come from `[CalibrationData]` of
`Rally\config.ini`. Free play is `[Credit] Freeplay` of `ShellData\ShellData.ini`.

**Force feedback**: computed by the game. `FFB_DAMPER` adds a damper, to calm a quick wheel.

**Link**: 1 to 4 cabinets, the game's own LAN play (Demonware).

- Transport: discovery by UDP broadcast on port 50000, then a session on UDP 3074 and TCP 8086.
- Identity: the game's `[Network] CabinetID` is answered from `LINK`, `Enabled` is answered 1; the files are
  not changed. Alone, the number is 1. The lowest number hosts at once; the others wait their number plus 3
  seconds for a lower one, then join it.
- `LINK = AUTO`: the cabinets find each other on UDP 50765 and each takes the smallest free number, in any
  start order. The search was checked on one PC; a race on two cabinets is not recorded.
- To race together: one cabinet picks Quick Race, the other presses Start during its countdown (about 15 s).
- With Revo's tracks, every cabinet votes and the most chosen track wins. The game gets a network number
  made from the Revo tracks found, so a cabinet only links with those that have the same ones.
- Checked with two cabinets with a list of addresses, Revo's tracks included.

Online: none.

**Lamps and outputs**: none. The game sends nothing to its I/O board.

**Known limits**:

- No service menu: it belongs to the Europa-R shell, absent from the known copies.
- The second cabinet does not always get the invitation to join; seen with and without Revo.
- Revo championships: the passage from one stage to the next and the results were never seen; on Safari the
  time may be too short to finish.
- Revo's Safari village shows stray lines, probably its overhead wires.
- The cameras were not tried linked or in a championship.

### Sega Racing Classic (`src`)

Sega RingEdge, 2009, 32 bits, Direct3D 9, `d1a.exe` (CRC32 `FC87F309`; service menu: the game with `-t`).
Plays alone and linked; both were checked on real cabinets, as was the wheel's force, judged right by its
driver.

**Native resolution**: 1280x720.

**Own options** (`[Game.src]`)

| Option | Values (default) | What it does |
|---|---|---|
| `DRIVE_DIP` | 0 to 7 (4) | The drive board's strength switches, taken at once |
| `PANEL_SPRING` | 0 to 100 % (20) | The centring spring of the cabinet's control panel; taken at once |
| `PALETTE_FIX` | true, false (true) | Colour RAM read in the middle of a texel: no red specks on NVIDIA boards |
| `CABINET` | 0 to 4 (0) | Number in the link; 0: found from the PC's address in `LINK` |
| `LINK` | empty, `AUTO`, addresses (empty) | The linked PCs, cabinet 1 first; in the file, not in the menu's table |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0-255, centre 128 | Steers |
| Accelerator | `P1_Gas` | pedal, 0-255 | Accelerates |
| Brake | `P1_Brake` | pedal, 0-255 | Brakes |
| Start | `P1_Start` | button | Start |
| Service | `P1_Service` | button | Service button |
| Test | `Test` | button | Test button |
| Coin | `P1_Coin` | button | Coin |
| View1 to View4 | `View1` to `View4` | buttons | VR1 to VR4, the four view buttons |
| Gear1 to Gear4 | `Gear1` to `Gear4` | buttons | 4-speed H shifter |
| GearUp, GearDown | `GearUp`, `GearDown` | buttons | Sequential shift, turned into the H shifter's gears |

Read from an emulated JVS board (837-14572, COM4). The gear is kept by windowsloader from 1 to 4: there is
no neutral. No key section of its own.

**Force feedback**: the drive board of the cabinet is simulated. `DRIVE_DIP` and `PANEL_SPRING` adjust it. Only with the
known `d1a.exe`.

**Link**
- Local: 2 to 4 cabinets, UDP 26666 (to the main cabinet) and 26665 (frames). The game sees its own network,
  192.168.75.k, translated to the PCs of `LINK`. `LINK` takes the same addresses on every PC, or `AUTO`
  (cabinets found by UDP 50765). Cabinet 1 is MAIN, the others are SUB with their number as car number. Role,
  car number and TOTAL NODES come from the link: nothing to set in the test menu with the known `d1a.exe`
  (another build needs its GAME ASSIGNMENTS). TOTAL NODES is the number of cabinets linked when the game's
  link starts: start them together. Raced with two real cabinets, their test menus set by hand at the time.
- Online: none.

**Lamps and outputs**: `RawDrive` (the drive board); `RawLamps`, with `LampView4`, `LampView2`, `LampLeader`,
`LampView3`, `LampView1`, `LampStart` (`lamp0` to `lamp5`); `RawLamps1`, with `LampRearBlue`, `LampRearGreen`,
`LampRearRed`, `LampWooferBlue`, `LampWooferGreen`, `LampWooferRed` (`lamp10` to `lamp15`).

**Known limits**
- Motor, lamps and automatic link assignments: the known `d1a.exe` only.
- On an empty save, the first change of GAME ASSIGNMENTS may be lost, and so may the first Service press in
  the test menu.

### Daytona Championship USA (`daytona3`) and New Season Edition (`daytona3nse`)

Sega PC, 2017 and 2019, 32-bit, Direct3D 11, `Daytona.exe` (CRC-32 `08823BEF`, version 171221, and
`9650CBB4`, version 190306; told apart by `Install.ini`). Both editions play, and both raced linked on two
real cabinets. Differences: the program's addresses, and the New Season Edition waits for the cabinet's SKU
from the shell, which windowsloader gives.

**Native resolution**: 1920x1080.

**Own options** (`[Game.daytona3]` or `[Game.daytona3nse]`, the same table):

| Option | Values (default) | What it does |
|---|---|---|
| `FFB` | `BOARD`, `PORT` (`BOARD`) | `BOARD`: the cabinet's drive board, simulated. `PORT`: the force the game computes itself. Applied at once. |
| `DRIVE_DIP` | 0 to 7 (0) | The drive board's strength switches. Applied at once. |
| `PANEL_SPRING` | 0 to 100 % (20) | The cabinet's mechanical centring spring, with `FFB = BOARD`. Applied at once. |
| `CABINET` | 0 to 8 (0) | This cabinet's place in `LINK`; 0: found from the PC's address. |
| `CAMERA` | `AUTO`, `PICTURE` or a camera's name (`AUTO`) | Camera for the players' photos. `AUTO`: the PC's, else the emulated one; `PICTURE`: the emulated one. |
| `CAMERA_PICTURE` | JPG or PNG file (empty) | Picture shown by the emulated camera; empty: black. |
| `LINK` | addresses (empty) | Outside the options page: the cabinets' addresses, cabinet 1 first, the same list on each. Empty: alone. |

**Controls**:

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0 to 255, centre 127, or the calibration | Steers |
| Accelerator | `P1_Gas` | pedal, 0 to 255 | Accelerates |
| Brake | `P1_Brake` | pedal, 0 to 255 | Brakes |
| Start | `P1_Start` | button | Starts, confirms |
| View1 to View4 | `View1` to `View4` | buttons | VR1 red, VR2 blue, VR3 yellow, VR4 green |
| Gear1 to Gear4 | `Gear1` to `Gear4` | buttons | H shifter, gears 1 to 4 |
| GearUp | `GearUp` | button | Gear up |
| GearDown | `GearDown` | button | Gear down |
| Coin | `P1_Coin` | button | Coin, given to the game by the emulated shell |
| Service | `P1_Service` | button | Service credit, given to the game by the emulated shell |

Read from an emulated DirectInput joystick named "SEGA IO Controller". The steering range comes from
`[CalibrationData]` of `ShellData\ShellData.ini`; the pedals are not calibrated. The cabinet's `Shell.exe`
(credits, security challenge, SKU) is played by windowsloader on TCP 127.0.0.1:18888; free play is `[Credit]
Freeplay` of the same file.

**Force feedback**: `FFB = BOARD` simulates the drive board of the cabinet, adjusted by `DRIVE_DIP` and
`PANEL_SPRING`; `FFB = PORT` plays the force the game computes itself, which can swing a strong wheel. On a
program of another build, only `PORT` works.

**Link**: up to 8 cabinets.

- Settings: the same `LINK` list on each cabinet; `CABINET` is found from it. Cabinet 1 is the main one; the
  checked races had it started first. `LINK = AUTO` is not read by this game's own link code: the cabinet
  stays alone.
- Transport: the game only knows the network 192.168.1.0/24, cabinet N being 192.168.1.N; windowsloader
  translates these addresses to the real ones of `LINK`. Discovery on TCP 26000, heartbeat on TCP 25000,
  ranking on TCP 5888, race data and photos by UDP broadcast, sent to each listed PC.
- `NumCabinets`, `CabinetID` and `TOTAL CABINETS` are answered from `LINK`; the files are not changed.
- The link needs a camera: without one, each cabinet drops the other after the network test. The PC's camera
  or the emulated one is enough.
- The firewall must let `Daytona.exe` in.
- Checked with two cabinets on both editions: lobby, same track, race together.

Online: none.

**Lamps and outputs**: `RawLamps`, the Model 2 lamp byte as the game makes it, with `LampLeader`,
`LampView4`, `LampView3`, `LampView2`, `LampView1`, `LampStart` (`lamp0` to `lamp5`); `RawDrive`, the drive
board.

**Known limits**:

- No test menu: it belongs to `Shell.exe`, of which only the messages are emulated.
- The simulated drive board has no recorded check at a real wheel in this game (the same program is approved
  in Sega Racing Classic). The wheel's calibration is on the list of things to fix.
- The New Season Edition's display is on the list of things to fix; its picture's placement and vJoy were
  not checked separately.

### Ford Racing Full Blown (`fordracing`)

Sega PC, 2006, 32-bit, Direct3D 9, `fordracing.exe` (known copy CRC-32 `EB788677`); `GameShell.exe` is its
service program. It plays whole races, in 4:3. Force feedback and a linked race were checked on real
cabinets.

**Native resolution**: 640x480.

**Own options** (`[Game.fordracing]`):

| Option | Values (default) | What it does |
|---|---|---|
| `CABINET` | 0 to 8 (0) | This cabinet's place in `LINK`; 0: found from the PC's address. |
| `FFB_STRENGTH` | 0 to 200 % (100) | Scales the game's force. Applied at once. |
| `FFB_DAMPER` | 0 to 100 % (50) | Damper played by the wheel itself, against its own speed. Applied at once. |
| `LINK` | addresses, `AUTO` or `OFF` (empty) | Outside the options page: the cabinets' addresses, the same list on each. Empty: alone. |
| `LINK_WAIT`, `LINK_NET` | ms (2500), address prefix (empty) | Outside the options page, for `LINK = AUTO`: the time it listens, the network card to use. |

The render size follows `[Display] WIDTH` / `HEIGHT`: 640x480, 800x600, 1024x768 or 1280x1024; the game takes any
other as 1600x1200.

**Controls**:

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0 to 255 or the calibration | Steers |
| Accelerator | `P1_Gas` | pedal, 0 to 255 or the calibration | Accelerates |
| Brake | `P1_Brake` | pedal, 0 to 255 or the calibration | Brakes |
| Start | `P1_Start` | button | Starts, confirms |
| ViewChange | `ViewChange` | button | Changes the camera |
| GearUp | `GearUp` | button | Gear up |
| GearDown | `GearDown` | button | Gear down |
| Test | `Test` | button | Used by `GameShell.exe`'s service menu |
| Service | `P1_Service` | button | Used by `GameShell.exe`'s service menu |

Read from an emulated Happ Controls UGCI board, USB HID (VID 078B, PID 0010, 8-byte reports). Its 10 other
switches (`Bit6` to `Bit15`) have no key. The ranges come from `data\calibration.ini`. windowsloader has no
coin input for it: the known copy runs in free play (`data\gamesettings.ini`).

**Force feedback**: computed by the game. The centring is stiff, and the force swings at its maximum while the wheels
spin: this is the game's. `FFB_STRENGTH` and `FFB_DAMPER` adjust it.

**Link**: up to 8 cabinets in `LINK`; the game's own maximum is not known.

- Transport: the Sega protocol of `net_sega.c`. The cabinets find each other by UDP broadcast, sent to each
  PC of `LINK`; ports 53001 to 53003 seen in use, ports from 54001 in the game's code.
- Identity: `CabinetPostion` (the game's spelling) of `gamesettings.ini` is answered from `LINK` and
  `CABINET`; the file is not changed.
- The race is chosen in MULTIPLAYER. Whether the start order matters is not known.
- Checked with two cabinets: the same countdown, each sees the other. `LINK = AUTO` is accepted; a try in
  this game is not recorded.

Online: none.

**Lamps and outputs**: no lamps. `RawDrive` gives the force.

**Known limits**:

- The service menu (`GameShell.exe`) stops at "SECURITY FAILURE 4": it wants the cabinet's iButton key, not
  emulated.
- No coins or credits outside free play.

### GRID (`grid`)

Codemasters for Sega Europa-R, 2008, 32-bit, Direct3D 9, `GRID.exe` (known copy CRC-32 `264E2CCF`, version
1.1). It plays alone and linked, the link checked on two real cabinets. The force feedback was checked
through vJoy; a check at a real wheel is not recorded.

**Native resolution**: not known: the settings of the known copies (1280x720, 1920x1080) were changed.

**Own options** (`[Game.grid]`):

| Option | Values (default) | What it does |
|---|---|---|
| `CABINET` | 0 to 6 (0) | This cabinet's place in `LINK`; 0: found from the PC's address. |
| `LINK` | addresses, `AUTO` or `OFF` (empty) | Outside the options page: the cabinets' addresses, cabinet 1 first, the same list on each. Empty: alone. |
| `LINK_WAIT`, `LINK_NET` | ms (2500), address prefix (empty) | Outside the options page, for `LINK = AUTO`: the time it listens, the network card to use. |

The game renders at the desktop's size: it is told `[Display] WIDTH` x `HEIGHT`, or at most 1920x1080 on
`AUTO`, as it runs out of memory above.

**Controls**:

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 10 to 245 or the calibration | Steers |
| Accelerator | `P1_Gas` | pedal, 30 to 200 or the calibration | Accelerates |
| Brake | `P1_Brake` | pedal, 30 to 200 or the calibration | Brakes |
| Start | `P1_Start` | button | Starts, confirms in the menus |
| ViewChange | `ViewChange` | button | Changes the camera |
| ResetCar | `ResetCar` | button | Puts the car back on the track |
| GearUp | `GearUp` | button | Gear up |
| GearDown | `GearDown` | button | Gear down |
| Replay | `Replay` | button | Instant replay |
| Pause | `Pause` | button | Pauses the game |
| LookBack | `LookBack` | button | Looks behind |

Read from an emulated DirectInput joystick named "SEGA IO Controller", after the game's
`actionMapSEGAController.xml`. The ranges come from `[CalibrationData]` of `ShellData\ShellData.ini`. The
PC's own controllers are hidden from the game. No boost or music button. windowsloader has no coin input for
it: the known copy runs in free play.

**Force feedback**: computed by the game. No option of its own: the general settings apply.

**Link**: 1 to 6 cabinets, the game's "party".

- Transport: discovery by UDP broadcast on 12000 and 12001, then UDP and TCP on 7342 and 7343. The firewall
  must let them in.
- Identity: `CabinetID` of `ShellData.ini` is answered from `LINK`; the lowest number hosts. windowsloader
  corrects two fields of the game's discovery server (territory, track pack), without which no search is
  answered.
- To race together: Start on cabinet 1 ("WAIT TO START MULTIPLAYER"), then on the others.
- Checked with two cabinets: the same countdowns, one race with four computer cars. `LINK = AUTO` is
  accepted; a try in this game is not recorded.

Online: none.

**Lamps and outputs**: no lamps. `RawDrive` gives the force.

**Known limits**:

- No service menu: the Europa-R shell needs a Dinkey hardware key, not emulated.
- No coins or credits outside free play.
- The picture's placement was not measured in every display mode.

### DiRT Showdown (`showdown`)

Codemasters for Sega Amusements, PC, 2015, 32-bit, Direct3D 11, `Showdown.exe` (known copy CRC-32
`879BB2CD`, version 1.2). It plays alone and linked; the force feedback was set at a real wheel and the link
checked on two real cabinets.

**Native resolution**: 1280x720, on a 1920x1080 screen.

**Own options** (`[Game.showdown]`):

| Option | Values (default) | What it does |
|---|---|---|
| `CABINET` | 0 to 8 (0) | This cabinet's place in `LINK`; 0: found from the PC's address. |
| `FFB_DAMPER` | 0 to 100 % (100) | Damper played by the wheel itself, against its own speed. Applied at once. |
| `FFB_STRENGTH` | 0 to 200 % (70) | Scales the game's force. Applied at once. |
| `LINK` | addresses, `AUTO` or `OFF` (empty) | Outside the options page: the cabinets' addresses, cabinet 1 first, the same list on each. Empty: alone. |
| `LINK_WAIT`, `LINK_NET` | ms (2500), address prefix (empty) | Outside the options page, for `LINK = AUTO`: the time it listens, the network card to use. |

The render size follows `[Display] WIDTH` / `HEIGHT`, or the desktop, at most 1920x1080, on `AUTO`.

**Controls**:

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 10 to 245 or the calibration | Steers |
| Accelerator | `P1_Gas` | pedal, 30 to 200 or the calibration | Accelerates |
| Brake | `P1_Brake` | pedal, 30 to 200 or the calibration | Brakes |
| Start | `P1_Start` | button | Starts, confirms |
| ViewChange | `ViewChange` | button | Changes the camera |
| Boost | `Nitro` | button | Boost |
| MusicUp | `MusicUp` | button | Next music |
| MusicDown | `MusicDown` | button | Previous music |
| ResetCar | `ResetCar` | button | Puts the car back on the track |

Read from an emulated DirectInput joystick named "SEGA IO Controller", after the game's
`sega_controller.xml`; it is also shown as a HID device, without which the game drops it. The ranges come
from `[CalibrationData]` of `ShellData\ShellData.ini`. No gear, pause, replay or look-back button. The Sega
shell's messages (TCP 127.0.0.1:18888) are answered by windowsloader, which announces one credit in free
play. `[Audio] AttractMusic` of that file above 3, left by a later shell, is read as 2: the game crashed on it.

**Force feedback**: computed by the game. It is made for a heavy wheel: at full scale and without damper, a quick wheel
swings by itself. `FFB_STRENGTH` and `FFB_DAMPER` adjust it.

**Link**: up to 8 cabinets in `LINK`; the game's own maximum is not known.

- Transport: discovery by UDP broadcast on 1240, then TCP and UDP on 1001; the race session on 1000 and
  1250, held by cabinet 1 in the race checked.
- Identity: `CabinetID` of `ShellData.ini` is answered from `LINK`; the file is not changed.
- To race together, choose MULTI-PLAYER; no screen waiting for opponents was seen.
- Checked with two cabinets: one race, the same points on both. `LINK = AUTO` is accepted; a try in this
  game is not recorded.

Online: none.

**Lamps and outputs**: no lamps. `RawDrive` gives the force.

**Known limits**:

- No service menu: the Sega shell needs a Dinkey hardware key, not emulated.
- Free play only: with `[Credit] Freeplay = 0`, there is no coin input to add a credit.
- The game's Rapture3D sound driver is refused (it crashes without its registry settings); OpenAL's
  DirectSound one is used.

### Sonic & Sega All-Stars Racing (`ssasr`)

Sega RingWide, 2011, 32 bits, Direct3D 9, `game.exe` (CRC32 `CEDBD852`), 1280x720. Service menu:
`gametest.exe`, opened by the Test button. Plays; raced alone, and linked with two real cabinets.

**Native resolution**: 1280x720.

**Own options** (`[Game.ssasr]`)

| Option | Values (default) | What it does |
|---|---|---|
| `FREE_PLAY` | true, false (true) | Free play; false: one game a coin |
| `FFB_FULL` | true, false (true) | Board at full strength: the game's maximum force and gain are left out |
| `FFB_GAIN` | 0 to 400 % (100), 0 or AUTO: automatic | This game's torque and vibration. Automatic: the reduction the game asks is made up for |
| `CABINET` | 0 to 8 (0) | Number in the link; 0: from the PC's address in `LINK` |
| `VIRTUAL_DISPLAY` | `AUTO`, `<width>x<height>`, `OFF` (`AUTO`) | Screen size told to the game; `AUTO`: 1280x720 when the real screen is smaller |
| `LINK` | empty, `AUTO`, addresses (empty) | The linked PCs, cabinet 1 first; in the file, not in the menu's table |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0-255, centre 128 | Steers |
| Accelerator | `P1_Gas` | pedal, 0-255 | Accelerates |
| Drift | `P1_Brake` | pedal, 0-255 | The cabinet's drift pedal |
| Start | `P1_Start` | button | Start |
| Service | `P1_Service` | button | Service button |
| Test | `Test` | button | Test button |
| Coin | `P1_Coin` | button | Coin |
| Item | `Action` | button | Uses the item |

Read from an emulated JVS board through the `mxjvs` driver (COM4 for `gametest.exe`). No key section of its
own.

**Force feedback**: computed by the game, for a Sega servoboard, emulated. `FFB_FULL` and `FFB_GAIN` set its
strength.

**Link**
- Local: up to 8 cabinets, UDP 47616, 47872 (broadcast) and 48879 (presence), on the game's network
  192.168.88.k translated to the PCs of `LINK` (the same list on every PC, or `AUTO`). Each cabinet takes its
  address from its number in the link; the test menu's CABINET ID is no longer needed. Start is pressed on
  each cabinet to join the race. Raced with two real cabinets.
- Online: none.

**Lamps and outputs**: `RawDrive` (the servoboard); the JVS board's outputs as `RawLamps` and `RawLamps1`, with the
names of `gametest.exe`'s OUTPUT TEST: `LampStart`, `LampLeader` (`lamp0`, `lamp1`), `LampItemRed`, `LampItemGreen`,
`LampItemBlue` (`lamp4`, `lamp2`, `lamp5`), `LampSideRed`... (`lamp6` to `lamp8`), `LampWooferRed`... (`lamp9` to
`lamp11`), `LampSeatRed`... (`lamp12` to `lamp14`), red, green, blue.

**Known limits**
- The Test button opens `gametest.exe` and its EXIT goes back to the game.
- The force's direction is right in the test menu (a simulated wheel); at a real wheel it is not recorded as confirmed.
- More than two cabinets never checked.

### K.O. Drive (`kodrive`)

Sega RingWide, 2013, 32 bits, Direct3D 9, `M-DriveR_RingWide.exe` (CRC32 `0C2B0515`; service menu:
`TestMode.exe`, with `-t`, opened by the Test button). Plays; raced alone, and linked with two real cabinets.

**Native resolution**: 1024x600, that of `M-DriveR_RingWide original.exe`; the other programs are changed to 1920x1080.

**Own options** (`[Game.kodrive]`)

| Option | Values (default) | What it does |
|---|---|---|
| `FFB_FULL` | true, false (true) | Board at full strength: the game's maximum force and gain are left out |
| `FFB_GAIN` | 0 to 400 % (100), 0 or AUTO: automatic | This game's torque and vibration. Automatic: the reduction the game asks is made up for |
| `CABINET` | 0 to 6 (0) | Number in the link; 0: from the PC's address in `LINK`. Cabinet 1 leads the race |
| `LINK` | empty, `AUTO`, addresses (empty) | The linked PCs, cabinet 1 first; in the file, not in the menu's table |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0-255, centre 128 | Steers |
| Accelerator | `P1_Gas` | pedal, 0-255 | Accelerates |
| Brake | `P1_Brake` | pedal, 0-255 | Brakes |
| Start | `P1_Start` | button | The cabinet's single START/WEAPON button |
| Service | `P1_Service` | button | Service button |
| Test | `Test` | button | Test button |
| Coin | `P1_Coin` | button | Coin |

Read from an emulated JVS board through the `mxjvs` driver (COM4 for `TestMode.exe`). No key section of its
own.

**Force feedback**: computed by the game, for a Sega servoboard, emulated. `FFB_FULL` and `FFB_GAIN` set its
strength.

**Link**
- Local: 2 to 6 cabinets, UDP 11882, on the game's network 192.168.99.k translated to the PCs of `LINK` (the
  same list on every PC, or `AUTO`). LINK ID, TOTAL MACHINE and GROUP ID (A) come from the link: nothing to
  set in the test menu. TOTAL MACHINE is the number of cabinets in `LINK`: all of them must be running.
  Cabinet 1 leads. Raced with two real cabinets.
- Online: none.

**Lamps and outputs**: `RawDrive` (the servoboard); the JVS board's outputs as `RawLamps` and `RawLamps1`, with the
names of `TestMode.exe`'s OUTPUT TEST: `LampMarquee` (BILLBOARD, `lamp1`), `LampStartRed`, `LampStartGreen`,
`LampStartBlue` (START/WEAPON: `lamp4`, `lamp2`, `lamp5`), `LampSideLRed`... (the left side: `lamp6` to `lamp8`) and
`LampSideRRed`... (the right one: `lamp9` to `lamp11`), red, green, blue.

**Known limits**
- The "1080P" program (CRC32 `9B1CC57C`) draws its 2D screens in the top left corner only; the original one
  draws at 1024x600.
- The force's direction is right in the test menu (a simulated wheel); at a real wheel it is not recorded as confirmed.
- More than two cabinets never checked.

### Let's Go Safari (`lgs`)

Sega RingWide, 2014, 32 bits, Direct3D 9, `GameSampR_RingWide.exe` (CRC32 `02E0DDB6`), 1280x720. Service menu:
`GameTestR_RingWide.exe`, opened by the Test button. Plays on a PC (course choice, driving, quiz, next zone). On a real cabinet it starts
and its key bindings were read in the log; a game played there is not recorded.

**Native resolution**: 1280x720.

**Own options** (`[Game.lgs]`): None.

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0-255, centre 128 | Two switches for the game: left at 96 or less, right at 160 or more |
| Accelerator | `P1_Gas` | pedal, 0-255 | Not read by the game |
| Brake | `P1_Brake` | pedal, 0-255 | Not read by the game |
| Start | `P1_Start` | button | Not wired to the game: the course buttons choose |
| Service | `P1_Service` | button | Service button; next line in the test menu |
| Test | `Test` | button | Test button |
| Coin | `P1_Coin` | button | Coin |
| Course1 to Course4 | `View1` to `View4` | buttons | The four course buttons |
| ViewChange | `ViewChange` | button | Changes the view |
| Wiper | `Wiper` | button | Windscreen wiper |
| Horn | `Overtake` | button | Horn |
| Firework | `Action` | button | Firework |
| LeverUp, LeverDown | `GearUp`, `GearDown` | buttons | Lever up, down |

Read from an emulated JVS board (837-14895) through the `mxjvs` driver, switches only. No key section of its
own.

**Force feedback**: no motor. The game's vibration is played as a light shake, adjusted by `FFB_GAIN_SINE`.

**Link**: None. The game is for two players on one cabinet. Online: none.

**Lamps and outputs**: the JVS board's outputs as `RawLamps` and `RawLamps1`: `vibration` (`lamp5`),
`LampCourse1` to `LampCourse4`, `LampFirework`, `LampHorn`, `LampWiper`, `LampView1` (`lamp6` to `lamp13`);
`lamp0` is the coin blocker.

**Known limits**
- A game played on a real cabinet, with its wheel, is not recorded.

### Initial D Arcade Stage 6 AA, 7 AAX and 8 Infinity (`initiald6`, `initiald7`, `initiald8`)

Sega RingEdge, 32 bits, OpenGL, one module for the three games. 6 AA (2011): `id6_dump_.exe`,
`InitialD6_GLW_RE_SBUU.exe`. 7 AAX (2012): `InitialD7_GLW_RE_SBYD_dumped_.exe`, `InitialD7_GLW_RE_SBYD.exe`.
8 Infinity (2014): `InitialD8_GLW_RE_SBZZ_redumped_.exe`, `InitialD8_GLW_RE_SBZZ_redumped4k_.exe`.
Races played. On real cabinets the games start and find each other (see Link); no linked race was played to
its end. The player's card was checked on a PC.

**Native resolution**: 1360x768 for the three; 640x480 was accepted too.

**Own options** (`[Game.initiald6]`, `[Game.initiald7]`, `[Game.initiald8]`, the same for the three)

| Option | Values (default) | What it does |
|---|---|---|
| `TITLE_SERVER` | `LOCAL`, `ARTEMIS` (`ARTEMIS`) | Network services played on the PC, or taken from a server |
| `TITLE_HOST` | address (empty) | The server; empty: offline |
| `TITLE_PORT` | port (8088) | The server's HTTP port |
| `AIME_ACCESS_CODE` | 20 digits (empty) | The card's number; empty: guest. A card bought in the game has its number written here |
| `CARD_READER`, `CARD_READER_DEVICE` | `EMULATED`, `PCSC`, `PN532`, `SEGA`, `PICO` (`EMULATED`); device (empty) | Emulated card or real reader (MIFARE, FeliCa); device: PC/SC name or serial port, `COM5:38400` |
| `FREE_PLAY` | true, false (true) | Free play, written to the board's settings (`wl_eeprom.bin`); on an empty save, from the next start |
| `FREE_PLAY_DCOIN` | true, false (false) | 8 Infinity only: in free play, the D coin purchase (Factory, car settings: the offer given without a credit) and the stamp card kept; the original game removes them in free play |
| `FFB_FULL` | true, false (true) | Board at full strength: the game's maximum force and gain are left out |
| `FFB_GAIN` | 0 to 400 % (100), 0 or AUTO: automatic | This game's torque and vibration. Automatic: the reduction the game asks is made up for |
| `WHEEL_FAST_START` | true, false (false) | A shorter start of the wheel with the emulated board; keep false when the emulated board drives a real motor |
| `LINK` | empty, addresses, `AUTO` (empty) | The PCs of the in-store battle, cabinet 1 first |
| `CABINET` | 0 to 8 (0) | Number in the link, the seat for 1 and 2; 0: from the PC's address |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0-255, centre 128 | Steers |
| Accelerator | `P1_Gas` | pedal, 0-255 | Accelerates |
| Brake | `P1_Brake` | pedal, 0-255 | Brakes |
| Start | `P1_Start` | button | Start |
| Service | `P1_Service` | button | Service button; next line in the test menu |
| Test | `Test` | button | Test menu (a press is made at least 2.5 s long) |
| Coin | `P1_Coin` | button | Coin |
| ViewChange | `ViewChange` | button | Changes the view |
| Up, Down, Left, Right | `SelectUp`, `SelectDown`, `SelectLeft`, `SelectRight`; `MenuUp`, `MenuDown`, `MenuLeft`, `MenuRight` | buttons | The menus' buttons (UP, DOWN, LEFT, RIGHT SW): `Select*` (keyboard) or `Menu*` (the d-pad by default) |
| GearUp, GearDown | `GearUp`, `GearDown` | buttons | The shift lever pushed up (gear up) or pulled down (gear down) while held |
| LeverUp, LeverDown | `LeverUp`, `LeverDown` | buttons | The same, for a real lever on an encoder; none by default |
| Gear1 to Gear6 | `Gear1` to `Gear6` | buttons | An H shifter, held: the game's manual gearbox engages that gear |
| Card | `P1_Card` | button | The emulated card in and out (Insert by default) |

Read from an emulated JVS board (837-14572: COM4 for 6 AA, the `mxjvs` driver for 7 AAX and 8 Infinity). The
lever is sequential: the games read only its up and down switches, on player 2's bits 13 and 12 (their test
menu's GEAR POSITION shows UP, DOWN or N); the menus' buttons are player 1's bits 13 to 10. A held `Gear1`
to `Gear6` is written into the car's gear by the game's manual gearbox itself (6 AA +0x16e91c, 7 AAX +0x180a7b,
8 Infinity +0x6dbf60), up to the car's top gear (6th is 5th on a 5-speed), each frame it is held: the car is in
the lever's gear whatever gear the race started in (story races start rolling, in 4th or 5th). Let go
(neutral), the car keeps its gear: the games' MT has no neutral. Only in MT: in AT the game shifts itself.
Where that code is not found (another build, Initial D 6's packed program), windowsloader counts the gear from
1st and sends as many pushes or pulls as there are gears to the one chosen. The games' own DirectInput reading of the PC's wheels, pads and
keyboard is hidden: each control reaches them once, through the JVS board. No key section of their own.

**Force feedback**: computed by the game, for a Sega servoboard, emulated. `FFB_FULL` and `FFB_GAIN` set its
strength.

**Start**: shortened for the three games: ALL.Net's first report no longer waits up to 60 s, nor the game 3 s
after each display mode change in windowed mode. `WHEEL_FAST_START` shortens it further; false by default,
as the emulated board may drive a real motor. Without a server 8 Infinity waits for one: about 2 minutes, over 4
when a server is set but does not answer.

**Link**
- Local, the in-store battle: two seats, cabinets 1 and 2 of `LINK`. windowsloader writes pair A, seats 1 and
  2, into the game's settings (on an empty save, at the second start) and takes it back without `LINK`. A
  third cabinet and up keep the settings of their test menu. Each cabinet has its own network card,
  192.168.1.(10+k), and its own board serial number. The games' UDP broadcasts go to `TITLE_HOST` and to the
  other PCs. A server with the shop's server box is needed, on a PC that is no cabinet. `LINK = AUTO` works,
  but written addresses are the advised setting. Checked on two real cabinets: 8 Infinity kept its pair and
  opened co-op and in-store battle, 7 AAX kept its pair, 6 AA found both sides, up to the screen before the
  race.
- Online: an ArcServer named by `TITLE_HOST`. It brings ALL.Net and the player's card (HTTP, `TITLE_PORT`),
  the events and the matching (51783, 51784), the shop's server box (UDP 51457) and billing (8443). Without it
  the games run offline, as a guest or with the card's file kept in the write folder (`cards\<number>.bin`).
  A card written while the server was away is sent at its next insertion; if it was also played elsewhere
  meanwhile, the server's is used and the file kept as `<number>.old.bin`.
- A card bought in the game (the player's not put in before Start) is kept under `AIME_ACCESS_CODE`, or the
  real reader's card, only when that number has no card yet: no file beside the game and the server answering
  404. Otherwise (a card there, or the server not answering) it is kept beside the game only, as
  `cards\<number>-bought-<date>.bin`, never sent to the server: the player's card is not overwritten. That
  file is written before the server is asked (the game closed meanwhile keeps the card) and removed once the
  card has its number. An empty `AIME_ACCESS_CODE` still starts a new card, with a number of its own.
- The server list: ArcServer behind a public name lists its public address for the game database, the
  matching, the events and their checks. On the network module's ports (TCP 51783, 51784, 51882; UDP 51457,
  51353, 51354; 6 AA's and 7 AAX's own ports, taken to these) any other address is sent to `TITLE_HOST`, so
  a PC on the server's own network reaches it without the router going out and back in (error 5112, "DB
  Server Checked : NG" otherwise); the answers are shown to the game as coming from the listed address. Left
  as they are: 127.x, the cabinet's network, 192.168.37.x and the other cabinets of `LINK`.

**Lamps and outputs**: `RawDrive` (the servoboard); the JVS board's outputs as `RawLamps` and `lamp<n>`, named
from the OUTPUT TEST: `LampStart`, `LampView1` (`lamp0`, `lamp1`), `LampUp`, `LampDown`, `LampLeft`, `LampRight`
(`lamp6` to `lamp9`). 8 Infinity's colour LED is not sent.

**Known limits**
- No linked race played to its end; no complete race checked without a server.
- The force's direction is right in the test menu's FORCE FEEDBACK of 6 AA and 7 AAX (a simulated wheel); not recorded
  as checked in 8 Infinity, nor at a real wheel for the three.
- 7 AAX: CLEAN STOCKER and CLEAN ROLLER of the card unit never end; ViewChange leaves them. The effect of
  `FREE_PLAY` is not recorded as checked in this game.
- 8 Infinity's `..._dumped_.exe` does not start: it lacks the Visual C++ 2008 manifest.

### Initial D Arcade Stage Zero Ver.1.31 and Ver.2 (`idz`)

Sega Nu, 2017, 64 bits, Direct3D 11, `InitialD0_DX11_Nu.exe` (CRC32 `CF32AFCE` for 1.31, `C7F92CFF` for 2.30).
The launcher also starts `amdaemon.exe` and the shop's `ServerBoxD8_Nu_x64.exe`. Both versions were raced as a
guest on a PC and start without a server on real cabinets; 2.30's in-store battle was played on two of them.

**Native resolution**: 1920x1080 for 1.31, to confirm: its cabinet settings ask for it, the model of its game settings says
1360x768. Ver.2: only that model is known, 1360x768.

**Own options** (`[Game.idz]`, for both versions)

| Option | Values (default) | What it does |
|---|---|---|
| `LANGUAGE` | `ENGLISH`, `JAPANESE`, `CHINESE` (`ENGLISH`) | Language of amdaemon's messages, not of the game |
| `TITLE_SERVER` | `LOCAL`, `ARTEMIS` (`ARTEMIS`) | Network services played on the PC, or taken from a server |
| `TITLE_HOST` | address (empty) | The server; empty: offline |
| `TITLE_PORT` | port (80) | The server's ALL.Net port |
| `USERDB_PORT` | port (10000) | The server's user database port; in the file, not in the menu's table |
| `AIME_ACCESS_CODE` | 20 digits (empty) | The emulated card's number; empty: no card. Taken at once |
| `CARD_READER`, `CARD_READER_DEVICE` | `EMULATED`, `PCSC`, `PN532`, `SEGA`, `PICO` (`EMULATED`); device (empty) | Emulated card or real reader (MIFARE, FeliCa); device: PC/SC name or serial port, `COM5:38400` |
| `FREE_PLAY` | true, false (true) | Free play, written to the board's EEPROM; on an empty save, from the next start |
| `FFB_FULL` | true, false (true) | Board at full strength: the game's maximum force and gain are left out |
| `FFB_GAIN` | 0 to 400 % (100), 0 or AUTO: automatic | This game's torque and vibration. Automatic: the reduction the game asks is made up for |
| `LINK` | empty or addresses (empty) | The PCs of the in-store battle, cabinet 1 first; no `AUTO` for this game |
| `CABINET` | 0 to 8 (0) | Number in the link; 0: from the PC's address |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0-0xFFFF, centre 0x8000 | Steers |
| Accelerator | `P1_Gas` | pedal, 0-0x3000 | Accelerates |
| Brake | `P1_Brake` | pedal, 0-0x3000 | Brakes |
| Coin | `P1_Coin` | button | Coin |
| Test | `Test` | button | Test menu |
| Service | `P1_Service` | button | Service button; next line in the test menu |
| Start | `P1_Start` | button | Start |
| ViewChange | `ViewChange` | button | Changes the view |
| Up, Down, Left, Right | `SelectUp`, `SelectDown`, `SelectLeft`, `SelectRight`; `MenuUp`, `MenuDown`, `MenuLeft`, `MenuRight` | buttons | The menus' buttons (UP, DOWN, LEFT, RIGHT SW): `Select*` (keyboard) or `Menu*` (the d-pad by default) |
| Gear1 to Gear6 | `Gear1` to `Gear6` | buttons | 6-speed H shifter, held: all let go, neutral |
| GearUp, GearDown | `GearUp`, `GearDown` | buttons | Sequential shift, turned into the H shifter's gears (0 to 6) |
| Card | `P1_Card` | button | The emulated card held on the reader (Insert by default) |

Read by amdaemon from an emulated JVS board (837-14572, `mxjvs` driver); the inputs go from the game's process
to it. The gear is kept between two presses of GearUp / GearDown, goes through neutral for 80 ms from one gear
to another, and goes back to 1st (or to the H shifter's gear) at each race's start, read from the game's trace.
No key section of its own.

**Force feedback**: computed by the game, for a Sega servoboard, emulated. `FFB_FULL` and `FFB_GAIN` set its
strength. The direction was checked with the game's FORCE FEEDBACK TEST.

**Link**
- Local, the in-store battle: addresses in `LINK` on every PC. Each cabinet has its own card,
  192.168.172.(10+k), and its own board serial number; the game's broadcasts are sent to each PC. The shop's
  server box runs on cabinet 1 only. SEAT NUMBER in the game's test menu must be the cabinet's number. Played
  with two real cabinets in Ver.2.30, ArcServer on a third PC. With 1.31: not known (the correction of the
  game's own address is made for 2.30). `CABINET` goes to 8; more than two never checked.
- Online: an ArcServer or ARTEMiS named by `TITLE_HOST`: ALL.Net (`TITLE_PORT`), Aime (22345) and the user
  database (10000). It brings the cards and the players' profiles. Without it ALL.Net and Aime are played on
  the PC and the game runs as a guest.

**Lamps and outputs**: the JVS board's outputs as `RawLamps` and `lamp<n>`, named from the OUTPUT TEST (1.31):
`LampStart`, `LampView1` (`lamp0`, `lamp1`), `LampUp`, `LampDown`, `LampLeft`, `LampRight` (`lamp6` to `lamp9`). The LED
board's (837-15070, COM11) first nine LEDs, `led0_r` to `led8_b`: LEFT UP 0, LEFT CENTER 1 and 2, LEFT DOWN 3, RIGHT UP 5,
RIGHT CENTER 6 and 7, RIGHT DOWN 8; `fet0` and `fet1`, SEAT LEFT and SEAT RIGHT, and `fet2` (0 to 255). `RawDrive`: the
servoboard.

**Known limits**
- 1.31 with a server: "ERROR 8008" (the ALL.Net router) shows, then the game goes on to its attract mode; not
  without a server. Cause not known.
- Cards and profiles need a server.
- The game may crash as Test opens GAME TEST MODE: start it again.
- 1.31: a passing "ERROR 8304" may show when the save of an earlier run is there; the game starts again by itself.
- SYSTEM TEST MODE quits the game: the Nu's system menu is not in the copies. `FREE_PLAY` sets what it would.

### Initial D THE ARCADE (`idac`)

Sega ALLS, 2021, 64 bits, Unreal Engine 4 (graphics API not known), `GameProject-Win64-Shipping.exe`, with
`AMDaemon\amdaemon.exe` started by the launcher. Checked on a PC only, not on a real cabinet: 2.80 reaches a
race, 1.70 its attract mode and menu; 2.71 and 3.21 were run too, how far is not recorded. The game list marks
it "to try".

**Native resolution**: not known.

**Own options** (`[Game.idac]`)

| Option | Values (default) | What it does |
|---|---|---|
| `CULTURE` | `JA`, `EN` (`JA`) | The game's language (`-culture=`) |
| `LANGUAGE` | `ENGLISH`, `JAPANESE`, `CHINESE` (`ENGLISH`) | Language of amdaemon's messages |
| `CABINET_TYPE` | `DZERO`, `SWDC` (`DZERO`) | Cabinet the kit is in: DIP 2 and the Aime reader's model (837-15286 or 837-15396) |
| `SEAT` | `S`, `1`, `2`, `3`, `4` (`S`) | DIP 1, 3, 4 and 5; `S`: alone, or `CABINET`'s seat when linked. Seat 1 is the delivery server |
| `FREE_PLAY` | true, false (true) | Free play, written to amdaemon's `sysfile.dat` |
| `TITLE_SERVER` | `LOCAL`, `ARTEMIS` (`ARTEMIS`) | Network services played on the PC, or taken from a server |
| `TITLE_HOST` | address (empty) | The server; empty: offline |
| `TITLE_PORT` | port (80) | The server's ALL.Net port |
| `AIME_ACCESS_CODE` | 20 digits (empty) | The emulated card's number; empty: no card. Taken at once |
| `CARD_READER`, `CARD_READER_DEVICE` | `EMULATED`, `PCSC`, `PN532`, `SEGA`, `PICO` (`EMULATED`); device (empty) | Emulated card or real reader (MIFARE, FeliCa); device: PC/SC name or serial port, `COM5:38400` |
| `FFB_CONSTANT` | 0 to 400 % (100) | The motor's torque |
| `FFB_RUMBLE` | 0 to 400 % (100) | The motor's vibration |
| `FFB_DAMPER` | 0 to 400 % (100) | The motor's damper |
| `FFB_CENTERING` | 0 to 400 % (100) | The pull to the centre |
| `INDRUN_PATCH` | file name (empty) | Fallback only: a patch file for `IndRun.dll`, segatools' format |
| `LINK` | empty, addresses, `AUTO` (empty) | The shop's PCs, cabinet 1 first |
| `CABINET` | 0 to 8 (0) | Number in the link; 0: from the PC's address. Only 1 to 4 are seats |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0-0xFFFF, centre 0x8000 | Steers |
| Accelerator | `P1_Gas` | pedal, 0-0xFFFF | Accelerates |
| Brake | `P1_Brake` | pedal, 0-0xFFFF | Brakes |
| Coin | `P1_Coin` | button | Coin |
| Test | `Test` | button | Test button |
| Service | `P1_Service` | button | Service button |
| Start | `P1_Start` | button | Start |
| ViewChange | `ViewChange` | button | Changes the view |
| Up, Down, Left, Right | `SelectUp`, `SelectDown`, `SelectLeft`, `SelectRight`; `MenuUp`, `MenuDown`, `MenuLeft`, `MenuRight` | buttons | The menus' buttons (UP, DOWN, LEFT, RIGHT SW): `Select*` (keyboard) or `Menu*` (the d-pad by default) |
| Gear1 to Gear6 | `Gear1` to `Gear6` | buttons | 6-speed H shifter, held: all let go, neutral |
| GearUp, GearDown | `GearUp`, `GearDown` | buttons | Sequential shift, turned into the H shifter's gears (0 to 6) |
| Card | `P1_Card` | button | The emulated card held on the reader (Insert by default) |

Read by amdaemon from an emulated USB HID board (837-15257 "IO4"). The shifter works as Initial D Zero's (the
same code), but no race start is read here: the gear is not set back to 1st. No key section of its own.

**Force feedback**: computed by the game, for a Sega motor board, emulated. Its four options weigh each part.

**Link**
- Local: `LINK` (addresses or `AUTO`) and `CABINET`, seats 1 to 4. Each cabinet has its own card,
  192.168.172.(10+k); the broadcasts are sent to each PC. Never checked with two cabinets.
- Online: an ArcServer or ARTEMiS named by `TITLE_HOST`: ALL.Net (`TITLE_PORT`), Aime (22345), title, matching
  and echo servers (the game's `*.sega-initiald.net` names are sent there). It brings cards and profiles.
  Without it ALL.Net and Aime are answered on the PC.

**Lamps and outputs**: the I/O board's 14 outputs as `RawLamps`. The LED board (837-15070, COM2) is answered,
its colours are not exported.

**Known limits**
- Never checked on a real cabinet, nor with a second one.
- With an empty write folder, the seat switches and free play are taken from the second start.

### Sega World Drivers Championship (`swdc`)

Sega ALLS, year not recorded, 64 bits, Unreal Engine 4 (graphics API not known),
`Todoroki-Win64-Shipping.exe` (CRC32 `3A971F3C`), started 5 s after `amdaemon.exe`. Plays alone as a guest
(race, results, game over) on a PC; its start, its steering adjustment and its inputs were checked on a real
cabinet. The game's texts are Japanese.

**Native resolution**: 1920x1080, to confirm: the game draws at the screen's size and names none.

**Own options** (`[Game.swdc]`)

| Option | Values (default) | What it does |
|---|---|---|
| `CABINET` | `CABINET`, `MINI` (`CABINET`) | Type of cabinet, not a link number: full (dashboard, LED board) or mini |
| `LANGUAGE` | `ENGLISH`, `JAPANESE`, `CHINESE` (`ENGLISH`) | Language of amdaemon's messages, not of the game |
| `TITLE_SERVER` | `LOCAL`, `ARTEMIS` (`ARTEMIS`) | Title server played on the PC, or taken from a server |
| `TITLE_HOST` | address (empty) | The server; empty: offline |
| `TITLE_PORT` | port (80) | The server's port |
| `AIME_ACCESS_CODE` | 20 digits (empty) | The emulated card's number; empty: no card. Taken at once |
| `CARD_READER`, `CARD_READER_DEVICE` | `EMULATED`, `PCSC`, `PN532`, `SEGA`, `PICO` (`EMULATED`); device (empty) | Emulated card or real reader (MIFARE, FeliCa); device: PC/SC name or serial port, `COM5:38400` |
| `FREE_PLAY` | true, false (true) | Free play, written to amdaemon's `sysfile.dat` |
| `FFB_FULL` | true, false (true) | Board at full strength: the game's maximum force and gain are left out |
| `FFB_GAIN` | 0 to 400 % (100), 0 or AUTO: automatic | This game's torque and vibration. Automatic: the reduction the game asks is made up for |
| `LINK` | empty, `AUTO`, addresses (empty) | The shop's PCs, main cabinet first |
| `VIRTUAL_DISPLAY` | `AUTO`, `<width>x<height>`, `OFF` (`AUTO`) | Screen size told to the game; `AUTO`: 1280x720 when the real screen is smaller |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0-0xFFFF, centre 0x8000 | Steers |
| Accelerator | `P1_Gas` | pedal, 0-0xFFFF | Accelerates |
| Brake | `P1_Brake` | pedal, 0-0xFFFF | Brakes |
| Coin | `P1_Coin` | button | Coin |
| Test | `Test` | button | Test menu |
| Service | `P1_Service` | button | Service button; next line in the test menu |
| Start | `P1_Start` | button | Start |
| ViewChange | `ViewChange` | button | Changes the view |
| Up, Down, Left, Right | `SelectUp`, `SelectDown`, `SelectLeft`, `SelectRight` | buttons | Move in the menus |
| PaddleLeft, PaddleRight | `GearDown`, `GearUp` | buttons | The wheel's paddles: gear down, gear up |
| Blue, Green, Red, Yellow | `View2`, `View4`, `View1`, `View3` | buttons | The wheel's four colour buttons |
| Card | `P1_Card` | button | Holds the emulated card on the reader |

Read by amdaemon from an emulated USB HID board (837-15257 "IO4"). In a full cabinet the wheel's buttons and
paddles go through the dashboard (838-15415, COM20). No built-in key section; a user may add `[Driving.swdc]`.

**Force feedback**: computed by the game, for a Sega servoboard, emulated. `FFB_FULL` and `FFB_GAIN` set its
strength.

**Link**
- Local: `LINK` on every PC; a cabinet's place comes from its PC's address in the list, the first one being
  the main cabinet (with `AUTO`, the first one started). Each cabinet has its own card, 192.168.172.(10+k);
  the broadcasts (UDP 40257) are sent to each PC. `LINK` takes up to 8 addresses; the game's own limit is not
  known, and no linked race is recorded.
- Online: an ArcServer or ARTEMiS named by `TITLE_HOST` (title server on `TITLE_PORT`, Aime on 22345): cards
  and profiles. Without it ALL.Net, Aime and the title server are played on the PC and the game runs as a
  guest. The matching server is a local stand-in that finds no opponent: no online race.

**Lamps and outputs**: the I/O board's 14 outputs as `RawLamps`, with `LampStart`, `LampView1` (`lamp0`, `lamp1`),
`LampUp`, `LampDown`, `LampLeft`, `LampRight` (`lamp6` to `lamp9`). Full cabinet: `speed`, `gear`, `rpm`, `dash_lamp0` to
`dash_lamp7`; `led0_r` to `led8_b` (0 to 255), which the OUTPUT TEST names LEFT UP (0), LEFT CENTER (1 to 3), LEFT DOWN
(4 to 6) and RIGHT UP (7, 8); `fet0` to `fet2`. Its RIGHT CENTER, RIGHT DOWN and SEAT LEDs are not sent yet. `RawDrive`:
the servoboard.

**Known limits**
- No network race: the matching answers one player only.
- The wheel's buttons and paddles do nothing with `CABINET = MINI`.
- The service menu's force feedback test shows "CHECKING..." for up to 20 seconds before it opens.
- As a guest, "Continue?" starts on No: the left paddle goes to Yes, Start confirms.
- STEER ADJUSTMENTS appears about two minutes after the first start of an empty write folder: hold Start.
- The LED board's blinking and fading are not played, the colour is sent as it is.

### Storm Racer G (`srg`)

Sega "Arcade PC Based", year not known, 32-bit, Direct3D 9, OpenAL, `racing.exe` (known copy CRC-32
`E5A27313`). It plays with reservations: coin, Start, menus and race work, and a linked race was checked on
two real cabinets, but its videos are black without their decoder and some buttons are not identified.

**Native resolution**: 1360x768.

**Own options** (`[Game.srg]`):

| Option | Values (default) | What it does |
|---|---|---|
| `CABINET` | 0 to 8 (0) | This cabinet's place in `LINK`; 0: found from the PC's address. |
| `VIRTUAL_DISPLAY` | `AUTO`, `OFF` or a size (`AUTO`) | Screen size told to the game. `AUTO`: 1360x768, only when the real screen is smaller (on 1920x240 the race ran at 8 to 12 frames/s otherwise). |
| `LINK` | addresses, `AUTO` or `OFF` (empty) | Outside the options page: the cabinets' addresses, the same list on each. Empty: alone. |
| `LINK_WAIT`, `LINK_NET` | ms (2500), address prefix (empty) | Outside the options page, for `LINK = AUTO`: the time it listens, the network card to use. |

**Controls**:

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0 to 255, centre 128 | Steers |
| Accelerator | `P1_Gas` | pedal, 0 to 255 | Accelerates |
| Brake | `P1_Brake` | pedal, 0 to 255 | Brakes |
| Boost | `Nitro` | button | The boost lever, sent fully pressed or released |
| Coin | `P1_Coin` | button | Adds one to the board's coin counter |
| Start | `P1_Start` | button | Starts, confirms |
| Button1 (0x001) | `ViewChange` | button | Role not confirmed |
| Button8 (0x008) | `SelectUp` | button | Role not confirmed |
| Button10 (0x010) | `SelectDown` | button | Role not confirmed |
| Button20 (0x020) | `SelectLeft` | button | Role not confirmed |
| Button40 (0x040) | `SelectRight` | button | Role not confirmed |
| Button100 (0x100) | `Test` | button | Role not confirmed |
| Button200 (0x200) | `P1_Service` | button | Role not confirmed |

Read from the cabinet's USB board (EasyUSB214x) through `usb_io.dll`, whose functions windowsloader
replaces; the board is never opened. The players' camera (`usb_cam.dll`) is answered not connected.

**Force feedback**: the game holds the wheel in a position, played as a spring: `FFB_GAIN_SPRING` adjusts it. The seat's
shakes are not played.

**Link**: up to 8 cabinets, one hosting the race.

- Transport: discovery on the multicast group 234.7.7.7, UDP 5002 (`racing.cfg`, `[network] mcast`), sent to
  each PC of `LINK`; then TCP 5001 to the host.
- The cabinets are told apart by their addresses. Whether the start order matters is not known. A fixed host
  list in `racing.cfg` would be taken as it is.
- Checked with two cabinets: one race of 15 cars, the other cabinet's car seen. `LINK = AUTO` is accepted; a
  try in this game is not recorded.

Online: the game kept its records (tracks, incomes, selections) on Wahlap's servers through `NetDbSync.dll`.
No server replaces them: every request is answered offline, and the game plays without them.

**Lamps and outputs**: `RawLamps` with `lamp0` to `lamp5`, the USB board's six lamps; `pwm0` to `pwm5` (0 to
255), its PWM lights. From the picture of its Light Testing page: `LampTop` (the round lamps at the top, `lamp0`),
`LampPanel` (the panel's buttons, `lamp2`), two round ones side by side at the panel's left (`lamp4`, then `lamp3`), the
large and the small chevrons (`pwm1`, `pwm3`). `lamp5` lights nothing on that picture. `RawDrive` gives the force.

**Known limits**:

- Videos are black unless the Windows Media Video 9 VCM decoder (`wmv9vcm`) is installed.
- The service menu, the wheel's calibration and the force at a real wheel have no recorded check.
- Multisampling is turned off, and the checkpoint signs are left out when the copy lacks their pictures.

## Namco

### Mario Kart Arcade GP DX (`mkdx`)

Namco System ES3, 32 bits, Direct3D 10, `MK_AGP3_FINAL.exe`. Five versions, told apart by the program's
build date: 1.05, 1.06 (USA), 1.06.35, 1.10 and 1.18 (1.10 also plays with a French translation mod). 1.18
and 1.10 play alone and were raced on two linked cabinets. 1.06.35 was raced alone on a real cabinet. 1.05
was raced on a PC only. 1.06 (USA) has its own code changes but was never tried. An unknown version starts
with the boards only, without the code changes for the key and the network: it may stop on an error.
1.05's program is limited to 2 GB, too little here: the launcher starts a copy of it without that limit, made in
`WRITE_DIR\mkdx\large-address` (beside the launcher without a write folder); the game's file is not changed.

**Native resolution**: 1360x768, for all the versions (1.05 and 1.06 USA not checked).

| | 1.05 | 1.06 (USA) | 1.06.35 | 1.10 | 1.18 |
|---|---|---|---|---|---|
| Program's CRC32 | `C7BD1948`, `3CED423E` | `2A5F62F3` | `81D94584` | `4D386327` | `280295A6` |
| Protection key | Sentinel HASP, bypassed | Sentinel HASP, bypassed | Sentinel HASP, bypassed | Namco USB key, emulated | Namco USB key, emulated |
| Card reader | NFC on COM4 | NFC on COM4 | NFC on COM4 | NFC on COM4 | `bngrw.dll` |
| Emulated Banapass card | no | no | no | no | yes |
| Test input | press: on, press again: off | same as 1.05 | same as 1.05 | on while held | on while held |
| Brake | pedal, and a switch past half way | same as 1.05 | same as 1.05 | pedal | pedal |
| Wheel force and camera settings | given ON by `CAMERA_WHEEL_ON` | same as 1.05 | same as 1.05 | set in the test menu | set in the test menu |
| Online (ALL.Net) | no | no | no | no | yes |
| Link | same code, never tried | same code, never tried | same code, never tried | checked on two cabinets | checked on two cabinets |
| PCB-ID when linked | set in the test menu | set in the test menu | set in the test menu | set in the test menu | taken from the link |
| Memory | launcher starts a copy allowed over 2 GB | not known | over 2 GB as it is | not known | over 2 GB as it is |

**Own options** (`[Game.mkdx]`)

| Option | Values (default) | What it does |
|---|---|---|
| `CABINET` | 0 to 4 (`0`) | The cabinet's number in the link; 0: found from the PC's address in `LINK` |
| `LINK` | addresses, `AUTO`, `OFF` (empty) | The cabinets' PCs, cabinet 1 first. In the menu for 1.10 and 1.18 only; the other versions read it from the file too |
| `TEXTURES` | `AUTO`, `SMALL`, `FULL` (`AUTO`) | Large 3D textures at half size, about 500 MB less memory. `AUTO`: only on a GPU with less than 768 MB of its own |
| `CAMERA_WHEEL_ON` | true, false (`true`) | 1.05 and both 1.06: the game reads NAMCAM and STEERING WHEEL REACTION as ON; its settings file is not changed |
| `AUTH_SERVER` | address (empty) | ALL.Net server (ArcServer, ARTEMiS). Shown for 1.10 and 1.18, useful for 1.18 only. Empty: offline |
| `BANAPASS_ACCESS_CODE` | 20 digits (empty) | The emulated card's number (1.18 only; shown for 1.10 too). Empty: no card is ever put down |
| `BANAPASS_CHIP_ID` | 32 hex digits (empty) | The emulated card's chip ID (1.18 only). Empty: made from the access code |
| `CARD_READER`, `CARD_READER_DEVICE` | `EMULATED`, `PCSC`, `PN532`, `SEGA`, `PICO` (`EMULATED`); name or port (empty) | A real card reader of the PC in place of the emulated one, all versions |
| `CAMERA`, `CAMERA_PICTURE` | `AUTO`, `PICTURE` or a camera's name (`AUTO`); picture file (empty: black) | Players' photos: the PC's camera, else a still picture |

`LINK_NET` and `LINK_WAIT` (read from the file, not in the menu) choose the network card and the search time
of `LINK = AUTO`.

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0 (left) to 65535, middle 32768 | Steers, chooses in the menus |
| Accelerator | `P1_Gas` | pedal, 0 to 65535 | Accelerates |
| Brake | `P1_Brake` | pedal, 0 to 65535 | Brakes (1.05, 1.06: also a switch past half way) |
| Item | `Action` | button | Uses the item, confirms |
| Mario | `Nitro` | button | The Mario button |
| Start | `P1_Start` | button | Sent to the board; no use seen in 1.18's switch test |
| Coin | `P1_Coin` | button | One coin per press |
| Test | `Test` | button | Opens the test menu, which lasts while the switch is on (see the table of versions) |
| Service | `P1_Service` | button | Service |
| MenuUp | `SelectUp` | button | Test menu, up |
| MenuDown | `SelectDown` | button | Test menu, down |
| Enter | `SelectEnter` | button | Test menu, confirms |
| Card | `P1_Card` | button | Puts the emulated Banapass card on the reader (1.18 only) |

Read through a JVS board, Namco NA-JV (COM3, 115200 bauds, 10-bit analog channels). Calibrate the wheel and
the pedals in the test menu. The game also sees a DirectInput "Namco Steering Wheel" with the same wheel,
pedals and buttons: it is the only game controller listed, the PC's own ones are hidden from it.

**Force feedback**: the game holds the wheel in a position, with a vibration: `FFB_GAIN_SPRING` and `FFB_GAIN_SINE`
adjust them. The game sends no force while the setting is OFF in its test menu: ハンドル反力の使用 (1.18),
Reaction force (French 1.10), STEERING WHEEL REACTION (1.05 and 1.06, turned ON by `CAMERA_WHEEL_ON`).

**Link**

- Local link, up to 4 cabinets, all of the same version (1.10 and 1.18 do not link together).
- Transport: UDP. Each cabinet announces itself by broadcast on port 20199, then they talk on port 20100
  (plus the group's number). windowsloader carries these packets between the PCs of `LINK` only; the
  firewall must let them in.
- Settings: the same `LINK = 192.168.1.21,192.168.1.22` line on each PC, or `LINK = AUTO` (the first cabinet
  started is number 1; UDP 50765). The game sees cabinet N at 192.168.112.(10 + N).
- Each cabinet needs its own PCB-ID (1 to 4), else error E24-03. 1.18 takes it from the link's number. In
  the other versions, set it in the test menu (1.10: Game options, Board ID).
- 1.18: a setting saved in the test menu while linked also saves that PCB-ID, which stays when the cabinet
  plays alone.
- Checked: 1.18 (two players and two computer karts) and 1.10 (two players) raced on two cabinets.
- Online: 1.18 only. The game asks the cabinet's own ALL.Net program, `AMCUS\AMAuthd.exe`, which must be
  started with windowsloader a few seconds before the game. `AUTH_SERVER` in `[Game.mkdx]` gives the
  server's address to both. The game then reaches the title server which that server names. Which profiles
  and rankings it brings depends on that server: not known here.
- Without a server the game stays offline, shows its offline banner and plays normally: its 36-hour offline
  limit is taken as not reached in 1.10 and 1.18 (no such change is made for 1.05 and 1.06).

**Lamps and outputs**: the JVS board's outputs as `RawLamps`, `RawLamps1` and `lamp0` to `lamp15`, with
`LampMario` (`lamp4`) and `LampItem` (`lamp5`); the cabinet's RGB LEDs, nine a group, as `led0_r`, `led0_g`, `led0_b`
to `led44_b` (0 to 15). As the LAMP TEST lights them:

| | 1.18 | 1.06 |
|---|---|---|
| SIGN | `led0` to `led8` | `led36` to `led44` |
| MONITOR SIDE | `led9` to `led17` | `led0` to `led8` |
| UNDER LAMP | `led18` to `led26` | `led27` to `led35` |

**Known limits**

- The wheel's force was received in races, but its direction was not confirmed by hand on a wheel.
- 1.18: a linked race has still to be played to its end.
- 1.18 runs at about 28 frames/s in a linked race on an old Intel GPU (HD 4600), 60 on an NVIDIA one.
  `TEXTURES` was not tried on 1.05 and 1.10, nor on an AMD GPU.
- 1.05 needs a place to write its copy of the program. With a write folder that cannot be used, it starts
  limited to 2 GB and may stay on a black screen after the attract mode.
- The card reader of 1.05, 1.06 and 1.10 (COM4) was never tried with a card.

### Wangan Midnight Maximum Tune 5, 5 DX+ and 6 (`wmmt5`, `wmmt5dxp`, `wmmt6`)

Namco System ES3X, 2014, 2016 and 2018, 64 bits, Direct3D 11, `wmn5r.exe` (5 and 5 DX+) and `wmn6r.exe` (6).
The three games share one module and the same boards. They play in Story mode, without a card, and their
two-player VS was raced on two real cabinets. 5 DX+ is told from 5 by its key library,
`hasp_windows_x64_106482.dll`.

| | 5 | 5 DX+ | 6 |
|---|---|---|---|
| Program's CRC32 | `51060B63` | `32E089BC` | `C4B9C773` |
| Files of its F: and G: drives | `F*`, `G*` beside the program | `F*`, `G*` beside the program | `TP` folder |
| Banapass reader | not played | not played | `bngrw.dll`: emulated or real card |
| Online | no | no | yes, not complete |

In the three, the HASP key and the arcade's terminal (the hall's card machine) are emulated, in free play.

**Native resolution**: 1360x768 for 5 DX+ and 6; 5 not checked.

**Own options** (`[Game.wmmt5]`, `[Game.wmmt5dxp]`, `[Game.wmmt6]`)

| Option | Values (default) | What it does |
|---|---|---|
| `HOLD_GEAR` | true, false (`false`) | The gear stays engaged when the H shifter is let go; taken at once |
| `CABINET` | 0 to 8 (`0`) | The cabinet's number in the link; 0: found from the PC's address in `LINK` |
| `LINK` | addresses, `AUTO`, `OFF` (empty) | The cabinets' PCs, cabinet 1 first, the same line on each |
| `AUTH_SERVER` | IP address (empty) | 6 only: the ALL.Net server (ArcServer). Empty: offline |
| `BANAPASS_ACCESS_CODE` | 20 digits (empty) | 6 only: the emulated card's number. Empty: no card is ever put down |
| `BANAPASS_CHIP_ID` | 32 hex digits (empty) | 6 only: the emulated card's chip ID. Empty: made from the access code |
| `CARD_READER`, `CARD_READER_DEVICE` | `EMULATED`, `PCSC`, `PN532`, `SEGA`, `PICO` (`EMULATED`); name or port (empty) | 6 only: a real card reader of the PC |

`LINK_NET` and `LINK_WAIT` are read from the file too, for `LINK = AUTO`.

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0 (left) to 65535, middle 32768 | Steers, chooses in the menus |
| Accelerator | `P1_Gas` | pedal, 0 to 65535 | Accelerates, confirms in the menus (there is no Start button) |
| Brake | `P1_Brake` | pedal, 0 to 65535 | Brakes |
| View | `ViewChange` | button | Changes the view |
| Interruption | `Action` | button | The cabinet's 乱入切替 button (challenges from other cabinets); its effect in play was not noted |
| ShiftUp | `GearUp` | button | Next gear, up to 6 |
| ShiftDown | `GearDown` | button | Previous gear, down to neutral |
| Gear1 to Gear6 | `Gear1` to `Gear6` | buttons | H shifter's positions, held |
| Coin | `P1_Coin` | button | Counted by the board (the game is in free play) |
| Test | `Test` | button | Test menu, while held |
| Service | `P1_Service` | button | Service |
| MenuUp | `SelectUp` | button | Test menu, up |
| MenuDown | `SelectDown` | button | Test menu, down |
| Enter | `SelectEnter` | button | Test menu, confirms |
| Card | `P1_Card` | button | 6 only: puts the emulated Banapass card on the reader |

Read through a JVS board, Namco NA-JV (COM3). The gear lever is an H read by four switches, which
windowsloader makes from the gear engaged; a held `Gear1` to `Gear6` wins over the stepped gear.

**Force feedback**: the game holds the wheel in a position, with a vibration: `FFB_GAIN_SPRING` and
`FFB_GAIN_SINE` adjust them. The direction was checked in a race on a cabinet. First turn the force ON in the
test menu: ステアリング反力の使用 in ゲーム設定 (5), STEERING POWER in GAME OPTIONS (5 DX+ and 6).

**Link**

- Local link: VS races, checked with two cabinets for each of the three games. `LINK` takes up to 8 PCs, but
  the game keeps 4 places for cabinets; more than two was never tried.
- Transport: UDP. The cabinets announce themselves to the multicast group 225.0.0.1 on port 50765;
  windowsloader sends these packets to each PC of `LINK`, and nothing to other machines.
- Settings: `LINK` and `CABINET` only, nothing in the test menu. Cabinet k is 192.168.92.(10 + k) to the
  game. Its board ID is k - 1 and its key has its own serial number. One cabinet may be started well after
  the other.
- To race: a player accepts VS in "Select VS acceptance". The player who starts on the other cabinet is
  asked "Challenge other racers?": hold the wheel to the right for YES.
- Online: 6 only, with `AUTH_SERVER`. As for Mario Kart Arcade GP DX 1.18, `AMCUS\AMAuthd.exe` must be
  started with windowsloader before the game. The game server then gets the game's connections. What it
  brings (cards, profiles) was not established.
- Without a server, the three games play offline as a guest. 6's server checks and its 36-hour offline limit
  are passed.

**Lamps and outputs**: the JVS board's outputs as `RawLamps`, `RawLamps1` and `lamp0` to `lamp15`, with, from the
LAMP TEST: `LampView1`, `LampIntrude` (`lamp4`, `lamp5`), `LampCabinet1` to `LampCabinet3` (`lamp8` to `lamp10`: SIGN,
SEAT BACK and GROUND EFFECT, which it lights together) and `LampMonitorSide` (`lamp11`). `lamp0` is the steering
motor's power, not a lamp; what the others are is not known.

**Known limits**

- 5 and 5 DX+: no card reader ("BANAPASSPORT CARDs cannot currently be used").
- 6 online: the game server's check at the start never ends by itself, so it is still skipped; what works
  online after that is not known.
- No camera.
- No coin mode: the emulated terminal only announces free play.

## Taito

### Battle Gear 4 (`bg4eng`)

Taito Type X+, 2006, 32 bits, Direct3D 9, `game.exe` (v2.03, export version), 800x600, 30 frames/s.
It plays; the force feedback is partly checked. Checked on cabinets: a linked race of two. The force
feedback's direction on a real wheel is not confirmed.

**Native resolution**: 800x600.

**Own options** (`[Game.bg4eng]`)

None. `LINK` and `CABINET` (the cabinet's number) are read from the file only.

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis (0..255, centre 128) | Steers, moves in the menus |
| Accelerator | `P1_Gas` | pedal (0..255) | Accelerator |
| Brake | `P1_Brake` | pedal (0..255) | Brake |
| Start | `P1_Start` | button | Start; chooses in the service menu |
| View | `ViewChange` | button | View |
| Hazard | `Hazard` | button | Hazard lights button |
| Overtake | `Overtake` | button | Overtake button |
| Side brake | `Handbrake` | button | Handbrake |
| Shift up, shift down | `GearUp`, `GearDown` | buttons | Sequential lever; move in the service menu |
| Service, test, coin | `P1_Service`, `Test`, `P1_Coin` | buttons | Service, test menu, coin |

Read as Battle Gear 4 Tuned: JVS board on COM2, steering board on COM1, the PC's controllers hidden.
windowsloader's menu also lists `P1_Clutch` and `Gear1` to `Gear6`: without effect here (no Pro cabinet). No
keys of its own.

**Force feedback**: computed by the game. No option of its own: the general settings apply.

**Link**

- Local: the same as Battle Gear 4 Tuned: up to 4 cabinets, UDP broadcast 8821 and TCP 9573, MACHINE NO set
  from the place in `LINK` or from `CABINET`. Checked with two cabinets, a race of two. It does not link with
  Tuned.
- Online: none supported.

**Lamps and outputs**: `LampView1` (1 from half the brightness on) with its brightness, `brightView1` (0 to 255), and
`LampRev` (`lamp3`, OVERREV), as the I/O TEST's LAMP TEST names them. `LampHazard` and `LampStart`, with `brightHazard`
and `brightStart`, the same way. The JVS board's other outputs are sent raw (`lamp<n>`).

**Known limits**

- A coin was not seen to credit: the copy checked is in FREE PLAY.

### Battle Gear 4 Tuned (`bg4`)

Taito Type X+, 2007, 32 bits, Direct3D 9, `game.exe` or `game4.exe` (v2.08, "2.8").
It plays, as the standard cabinet and as the Pro cabinet; the force feedback is partly checked. Checked on
cabinets: a full game and a linked race of two. The force feedback's direction on a real wheel is not
confirmed.

**Native resolution**: 800x600 for the standard cabinet, 1360x768 for the Professional one.

**Own options** (`[Game.bg4]`)

| Option | Values (default) | What it does |
|---|---|---|
| `CABINET` | `STANDARD`, `PRO` (`STANDARD`) | The cabinet's type, not its link number. Standard: 4:3, automatic or sequential gearbox. Pro: wide screen, clutch, H shifter, second JVS board |
| `HOLD_GEAR` | true, false (false) | Pro: the gear stays engaged when the H shifter is let go |
| `SPEAKERS` | `CABINET`, `STEREO` (`CABINET`) | `CABINET`: the game is told 7.1 speakers, Windows mixes them down. `STEREO`: no music |
| `NESYS_SERVER` | host[:port], `OFF` (`124.146.156.106`, port 80) | The NESYS server; `OFF` or empty: offline |
| `KEY_ID` | 7 letters or digits (empty) | The NESYS entry key's number. Empty: `OpenParrot\KeyId.txt` of the game's folder, else one is made |
| `ENTRY_KEY` | true, false (false) | The entry key is in its reader from the start. Read from the file, not in the options page |
| `CARD_READER`, `CARD_READER_DEVICE` | `EMULATED`, `PCSC`, `PN532`, `SEGA`, `PICO` (`EMULATED`); reader name or serial port (empty) | With a real reader, a card put on it becomes a NESYS entry key |
| `ARCSERVER` | host:port (empty) | Keeps the key made for each card. Empty or not reached: the same key is computed on the PC |

The Pro and standard types share one program: the game rewrites its `config.bin` and closes itself once
after a change of type; start it again. With a write folder, Pro's saves are kept apart in `bg4pro`.

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis (0..255, centre 128) | Steers, moves in the menus |
| Accelerator | `P1_Gas` | pedal (0..255) | Accelerator |
| Brake | `P1_Brake` | pedal (0..255) | Brake |
| Clutch | `P1_Clutch` | pedal (0..255) | Pro only, read in a race |
| Start | `P1_Start` | button | Start; chooses in the service menu |
| View | `ViewChange` | button | View |
| Hazard | `Hazard` | button | Hazard lights button |
| Overtake | `Overtake` | button | Overtake button |
| Side brake | `Handbrake` | button | Handbrake |
| Shift up, shift down | `GearUp`, `GearDown` | buttons | Sequential lever; move in the service menu |
| Gear 1 to 6 | `Gear1` to `Gear6` | buttons | Pro only: H shifter, held; none held is neutral. With a 5-speed car the 6th position is reverse |
| Entry key | `EntryKey` | button | Puts the NESYS key in its reader, or takes it out |
| Service, test, coin | `P1_Service`, `Test`, `P1_Coin` | buttons | Service, test menu, coin |

Buttons and pedals are read on an emulated JVS board (COM2); steering on the emulated Taito steering board
(COM1), position 1024..2044. The PC's DirectInput controllers are hidden from the game. No keys of its own.

**Force feedback**: computed by the game. No option of its own: the general settings apply.

**Link**

- Local: up to 4 cabinets, UDP broadcast 8821 (each car's state) and TCP 9573. `LINK` lists the PCs; the
  MACHINE NO is this PC's place in it, or the number `LINK = AUTO` finds (`CABINET` is the type here). No
  start order known to be needed. Checked with two cabinets, a race of two. Tuned does not link with Battle
  Gear 4: their packets differ.
- Online: NESYS over HTTP, `NESYS_SERVER` (default: the NESYS Revival Project's). The player is known by the
  entry key. The game asks it for store and event data, news, cars, course records, rankings and ghosts, and
  sends its results; play with the real server has not been checked here. Without it the game plays, with a
  network error shown at the start.

**Lamps and outputs**: `LampView1`, `LampHazard`, `LampKey` (the entry key's), `LampStart`, `LampRed`, `LampGreen`,
`LampBlue` (1 from half the brightness on), and their brightness, `brightView1` to `brightBlue` (0 to 255), as the
I/O TEST's LAMP TEST names them; what the three colours light is not known. `LampOnline` (`lamp2`) and `LampRev`
(`lamp3`, OVERREV). The JVS board's other outputs are sent raw: `lamp4`, `lamp6` and `lamp7` stay lit, for what is not
known. Pro's second board only drives the shifter's gate: not sent. Seen in the LAMP TEST on a PC, not on a cabinet yet.

**Known limits**

- Pro: the second JVS board's identity and the sides of the gate's sensors are supposed.
- A server that answers NESYS's requests with an HTTP error (404) was seen to crash the game.

### Chase H.Q. 2 (`chasehq2`)

Taito Type X2, 2007, 32 bits, Direct3D 9 (RenderWare), `game.exe` with `chq2.ini`, 800x600, 60 frames/s.
It plays. Checked on cabinets: a full game, the force feedback
(its default strength was chosen on a wheel) and a linked duel at 60 frames/s.

**Native resolution**: 800x600.

**Own options** (`[Game.chasehq2]`)

| Option | Values (default) | What it does |
|---|---|---|
| `CABINET` | 0 to 2 (0) | This cabinet's number in the link; 0: its PC's place in `LINK` |
| `FFB_STRENGTH` | 0 to 200 % (50) | Strength of the game's motor force |
| `FFB_AVERAGE` | 0 to 200 ms (0) | Averages the motor force over this time; 0: as the game sends it |
| `FFB_DAMPER` | 0 to 100 % (100) | Damper added by windowsloader, held by the wheel itself |
| `SOUND_VOLUME` | 0 to 100 % (100) | The game's volume in Windows' mixer; 0: left to the game |
| `SOUND_GAIN` | 0 to 20 dB (0) | Gain added to the game's sounds |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis (0..255, centre 128) | Steers, moves in the menus |
| Accelerator | `P1_Gas` | pedal (0..255) | Accelerator |
| Brake | `P1_Brake` | pedal (0..255) | Brake |
| Start | `P1_Start` | button | Start; chooses in the test menu |
| Shift up, shift down | `GearUp`, `GearDown` | buttons | Two-position lever: up is HIGH, down is LOW; it stays where it was put |
| Nitro | `Nitro` | button | PATO-NITRO button; down in the test menu |
| Shift nitro | `ShiftNitro` | button | SHIFT-NITRO button, on the lever |
| Service, test, coin | `P1_Service`, `Test`, `P1_Coin` | buttons | Service, test menu, coin |

Read on an emulated JVS board (COM2), analog channels 2 (steering), 3 and 4. The lever (SHIFT) moves up in
the test menu. The wheel and the pedals must be calibrated once there ("PLEASE CALIBRATE THE I/O FIRST"); the
result is kept in `rtc.dat`. The steering's calibration at each start is skipped. No keys of its own.

**Force feedback**: computed by the game. `FFB_STRENGTH`, `FFB_AVERAGE` and `FFB_DAMPER` adjust it.

**Link**

- Local: 2 cabinets, DirectPlay 8 on UDP 13400. Windows' DirectPlay feature must be on. Cabinet 1 is the
  host, cabinet 2 connects to `LINK`'s first PC; the network ID is the cabinet's number less 1. Start cabinet
  1 first: without an answer, the other one hosts by itself. Checked with two cabinets, a duel.
- When a cabinet quits, windowsloader closes its DirectPlay session first, so the other is told at once.
  Checked on two cabinets with 20261220-3, one race for each cabinet leaving: the other's race went on without a
  stop. Not measured with an earlier version.
- Online: none.

**Lamps and outputs**: `LampStart`, `LampBoost` (the PATO-NITRO button; 0 or 1), and `LampPato1` to `LampPato6`, the PATO LIGHT.
As brightness (0 to 255), `start_lamp`, the PATO-NITRO button's red `pato_lamp_r` and blue `analog1`, and `analog2`, `analog4`,
`analog5`, not known;
`LampPato1` to `LampPato6` are `lamp11`, `lamp5`, `lamp6`, `lamp8`, `lamp12`, `lamp7`. `lamp2` to `lamp4`, `lamp9`
and `lamp10` are the motor's bits.

**Known limits**

- The test menu's BGM and SE volumes are the game's own: 1.7 dB a step, factory value 8, full at 18 (BGM) and
  16 (SE). Raise them there first when the sound is weak.

### D1GP Arcade (`d1gp`)

Taito Type X2, 2009, 32 bits, Direct3D 9, `game.exe` (v2.02, export version), 1360x768, 30 frames/s.
It plays; the force feedback is partly checked. Checked on cabinets: games, the spring's return to the centre
and a linked battle. The link has not been tried again since DirectPlay runs without its NAT helper.

**Native resolution**: 1360x768.

**Own options** (`[Game.d1gp]`)

| Option | Values (default) | What it does |
|---|---|---|
| `CABINET` | 0 to 2 (0) | This cabinet's number in the link; 0: its PC's place in `LINK` |
| `FFB_DIRECT` | true, false (false) | The effects sent to the wheel, which plays them by itself; see Force feedback. Taken at once |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis | Steers, moves in the menus |
| Accelerator | `P1_Gas` | pedal | Accelerator |
| Brake | `P1_Brake` | pedal | Brake |
| Start | `P1_Start` | button | Start; also passes "Will you use a card?" without one |
| View | `ViewChange` | button | View |
| Shift up, shift down | `GearUp`, `GearDown` | buttons | Sequential lever |
| Side brake | `Handbrake` | button | Handbrake |
| Service, test, coin | `P1_Service`, `Test`, `P1_Coin` | buttons | Service, test menu, coin |

Buttons are read on an emulated JVS board (COM2). The wheel and the pedals are read through DirectInput:
windowsloader shows one virtual "Immersion TouchSense Steering Wheel" (X: wheel, Y: accelerator, Z: brake).
The game does not run without a mouse: a still one is given when the PC has none. No keys of its own.

**Force feedback**: the game's own DirectInput effects (shocks, vibrations, springs, dampers), each kind under its
general gain. By default, windowsloader works out their sum and sends one force, which suits any wheel; the dampers are
then left out, and the fastest vibrations (14 ms) are only approximate. With `FFB_DIRECT`, each effect is sent to
the player's wheel, which plays it by itself, as the cabinet's did: for a DirectInput wheel that handles effects.

**Link**

- Local: 2 cabinets, DirectPlay 8 on UDP 55555 (the client's own port is left to DirectPlay, 2302 and up).
  Windows' DirectPlay feature must be on. Cabinet 1 is HOST, cabinet 2 CLIENT, whatever the test menu's
  CONNECTION METHOD; the client finds the host by broadcast. Then LINK BATTLE in Mode Select. No start order
  known to be needed. Raced with two cabinets.
- Online: none supported.

**Lamps and outputs**: `LampStart` (`lamp8`); `LampView1`, `LampRed`, `LampGreen`, `LampBlue` (1 from half the brightness on)
and their brightness, `brightView1` to `brightBlue` (0 to 255), as the I/O TEST's LAMP-TEST names them. The JVS board's
other outputs are sent raw (`lamp<n>`).

**Known limits**

- The magnetic card reader and the card vendor (COM1) are not emulated: the game reports their error, and is
  played without a card.
- Alone, the start waits about 35 s on "Connection: FAILURE".
- Up to 20261219-5, all the shocks of a crash fell at once, at full force to their end. Corrected since (their shape,
  their delays, DirectInput's direction): checked in the game with a simulated wheel, not felt on a real one yet.

### Valve Limit R (`vlimitr`)

Taito Type X, 2005, 32 bits, Direct3D 9, `launcher.exe` (VL1.34JA), 640x480 in 16-bit colours.
Also known as Virtua R-Limit. It plays; the force feedback is partly checked. Checked on cabinets: games and a
linked race of two.

**Native resolution**: 640x480.

**Own options** (`[Game.vlimitr]`)

| Option | Values (default) | What it does |
|---|---|---|
| `CABINET` | 0 to 4 (0) | This cabinet's number in the link; 0: its PC's place in `LINK` |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis | Steers, moves in the menus |
| Accelerator | `P1_Gas` | pedal (0..255) | Accelerator |
| Brake | `P1_Brake` | pedal (0..255) | Brake |
| Start | `P1_Start` | button | Start |
| Nitro | `Nitro` | button | Nitro button |
| View | `ViewChange` | button | View |
| Side brake | `Handbrake` | button | Handbrake |
| Shift up, shift down | `GearUp`, `GearDown` | buttons | Sequential lever |
| Service, test, coin | `P1_Service`, `Test`, `P1_Coin` | buttons | Service, test menu, coin. Test is taken only on the screen that waits for it |

Buttons and pedals are read on an emulated JVS board (COM2), analog channels 1 (accelerator) and 2 (brake);
steering on the emulated Taito steering board (COM1). The PC's controllers are hidden from the game. The first
start asks "PLEASE CALIBRATE I/O DEVICE": calibrate the pedals in the test menu (I/O CHECK), again for each
new write folder. No keys of its own.

**Force feedback**: the game's effects for the Taito steering board: a force, a spring and a vibration, each under its
general gain.

**Link**

- Local: up to 4 cabinets, DirectPlay 8 on UDP 13400. Windows' DirectPlay feature must be on. The NETWORK-ID
  is this cabinet's number; cabinet 1 hosts and the others join it. Checked with two cabinets, a race of two;
  not known to have been tried again since DirectPlay runs without its NAT helper.
- Online: none supported.

**Lamps and outputs**: the JVS board's outputs, with `LampRev`, `LampStart`, `LampView1`, `LampBoost` (`lamp2` to
`lamp5`) and `LampPanel` (`lamp8`), as its I/O CHECK names them (NITRO for
`LampBoost`). What `lamp9` and `lamp10` are is not known.

**Known limits**

- The strengths of the spring and of the vibration are guesses: the board's own scales are not known.
- The game does not survive a reset of the graphics card: it crashes.

### Wacky Races (`wacky`)

Taito Type X2, year not known, 32 bits, Direct3D 9, `launcher.exe` with `wr.ini`, made for 800x600.
It plays with reservations: at other sizes its 2D screens are enlarged and centred, the 3D fills the screen.
The force feedback is partly checked. Checked on cabinets: games and a linked race of two.

**Native resolution**: 800x600.

**Own options** (`[Game.wacky]`)

| Option | Values (default) | What it does |
|---|---|---|
| `CABINET` | 0 to 4 (0) | This cabinet's number in the link; 0: its PC's place in `LINK` |
| `AIME_ACCESS_CODE` | 20 digits (empty) | The emulated card's number; empty: no emulated card |
| `CARD_READER`, `CARD_READER_DEVICE` | `EMULATED`, `PCSC`, `PN532`, `SEGA`, `PICO` (`EMULATED`); reader name or serial port (empty) | The card reader |
| `ARCSERVER` | host:port (empty) | Also keeps each card's password on an ArcServer; empty: on this PC only |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis (0..255, centre 128) | Steers, moves in the menus |
| Accelerator | `P1_Gas` | pedal (0..255) | Accelerator |
| Brake | `P1_Brake` | pedal (0..255) | Brake |
| Start | `P1_Start` | button | Start |
| View | `ViewChange` | button | View; SELECT in the test menu |
| Lever | `Action` | button | The slot's lever: uses an item |
| Card | `P1_Card` | button | Puts the emulated card on the reader |
| Service, test, coin | `P1_Service`, `Test`, `P1_Coin` | buttons | Service, test menu, coin |

Read on an emulated JVS board (COM2), analog channels 2 (steering), 3 and 4. "STEERING HAS NOT CALIBRATED" is
shown until the wheel is calibrated in the test menu. No keys of its own.

The game itself knows no card: it gives a password of 12 hexadecimal digits at the end of a single-player
game. windowsloader keeps it, with the player's name, for each card in `RuntimeData\Profiles`. A card put on
the reader on the car's choice opens the password's entry and fills it in.

**Force feedback**: computed by the game. No option of its own: the general settings apply.

**Link**

- Local: up to 4 cabinets, DirectPlay 8 on UDP 13405. Windows' DirectPlay feature must be on. Cabinet 1 hosts,
  the others connect to `LINK`'s first PC; the LINKID is the cabinet's number less 1. Start cabinet 1 first: a
  client waits about a minute, then hosts by itself. Checked with two cabinets, a race of two with separate
  cars, also straight after a game played alone.
- When a cabinet quits (Escape, the menu, Alt+F4, the game's own end), windowsloader closes its DirectPlay
  session first, so the others are told at once. Up to 20261220-2 included they found out only after about
  30 s, their race standing still when cabinet 1, the host, had quit. Measured with a test program on one PC
  (0.02 s instead of 32 s), then on two cabinets, cabinet 1 leaving: a stop of 29.6 s with 20261220-2, none with
  20261220-3; none either when cabinet 2 leaves. One race each.
- Online: none. `ARCSERVER` only keeps the cards' passwords.

**Lamps and outputs**: the JVS board's outputs raw (`lamp<n>`), with `LampStart`, `LampView1`, `LampPanel` (`lamp8`, `lamp7`,
`lamp12`), `LampSlot1` to `LampSlot3` (`lamp5`, `lamp11`, `lamp6`; the first two are also SEAT CENTER 1 and 2) and `LampSeat7`
(`lamp1`). The test menu's SEAT 1 to 6 light none. `lamp2` to `lamp4`, `lamp9` and `lamp10` are the motor's bits.

**Known limits**

- A coin was not seen to credit (checked in FREE PLAY only).

## Konami

### GTI Club: Supermini Festa! (`gticlub3`)

Konami PC, 2008, 32 bits, Direct3D 9, `gti3.exe` or `gti3japkey.exe`, 1360x768, made for 30 frames/s.
It plays; the force feedback is partly checked. Checked on cabinets: games and a linked race of two players
with two computer cars.

**Native resolution**: 1360x768.

**Own options** (`[Game.gticlub3]`)

| Option | Values (default) | What it does |
|---|---|---|
| `CABINET` | 0 to 8 (0) | This cabinet's number in the link; 0: its PC's place in `LINK` |

The common `[Display]` `WIDTH` and `HEIGHT` set the size the game draws at.

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis (0..255, centre 128) | Steers, moves in the menus |
| Accelerator | `P1_Gas` | pedal (0..255) | Accelerator; also taken as a button in the menus |
| Brake | `P1_Brake` | pedal (0..255) | Brake; also taken as a button in the menus |
| Start | `P1_Start` | button | Start |
| Shift up, shift down | `GearUp`, `GearDown` | buttons | Sequential lever |
| Action | `Action` | button | The cabinet's action button; its use in a race is not known here |
| Select up, down, left, right | `SelectUp`, `SelectDown`, `SelectLeft`, `SelectRight` | buttons | Move in the menus |
| Service, test, coin | `P1_Service`, `Test`, `P1_Coin` | buttons | Service, test menu, coin |

The Konami I/O board (ACIO "HBHI", COM2, `libacio.dll`) is not emulated: windowsloader writes the controls in
the game's memory at each frame and passes the board's checks at the start. The PC's controllers are hidden
from the game. No keys of its own.

**Force feedback**: computed by the game. None in the menus. No option of its own: the general settings apply.

**Link**

- Local: up to 8 cabinets in the option; the game's own maximum is not established. The cabinets find each
  other by UDP broadcast, ports 50002 and 50006. The CABINET ID is kept at this cabinet's number. Choose the
  in-store matching (STORE) on each. No start order known to be needed. Checked with two cabinets.
- Online: none (the maker's network is not emulated).

**Lamps and outputs**: `LampUp`, `LampDown`, `LampLeft`, `LampRight`, `LampStart`, `LampAction` (1 from half the
brightness on), and their brightness, `brightUp` to `brightAction` (0 to 255). As the board numbers them: `lamp2` to
`lamp7` (1 as soon as lit; they stay 0 with the game's own board, which is given the brightness only) and `bright2` to
`bright7` (0 to 31). `lamp0` and `lamp1` (`bright0`, `bright1`) are not used.
Not checked in the game yet.

**Known limits**

- The board's coin counter is not emulated; the copy checked is in free play.
- One report of computer cars too fast and passing through walls: no cause found.

### Road Fighters 3D (`rf3d`)

Konami PC, 2010, 32 bits, Direct3D 9, `jgt.dll` run by windowsloader's `wl_avsboot.exe`, 60 frames/s.
`jgt_link_cab2.dll` is accepted too. It plays. Checked on cabinets: full games at 60 frames/s
and a linked race of two. The vibration the game asks its wheel for is not played. Start it with `windowsloader "<game folder>\jgt.dll"`; `--avs-log` after it
adds Konami AVS's own log to windowsloader's.

**Native resolution**: 1920x1080, to confirm: the size the known copy draws at on any screen.

**Own options** (`[Game.rf3d]`)

| Option | Values (default) | What it does |
|---|---|---|
| `VIEW` | `2D`, `3D` (`2D`) | The view at the start. `3D`: both eyes' views, one line in two, for the cabinet's polarized screen and glasses |
| `CABINET` | 0 to 4 (0) | This cabinet's number in the link; 0: its PC's place in `LINK` |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis (0..65535, centre 32767) | Steers, moves in the menus |
| Accelerator | `P1_Gas` | pedal (0..65535) | Accelerator; starts and confirms (the cabinet has no Start button) |
| Brake | `P1_Brake` | pedal (0..65535) | Brake |
| View | `ViewChange` | button | View; confirms in the test menu |
| 2D/3D | `View1` | button | Changes between 2D and 3D, until the next start |
| Shift up, shift down | `GearUp`, `GearDown` | buttons | The H shifter one gear up or down, neutral to 6th |
| Gear 1 to 6 | `Gear1` to `Gear6` | buttons | H shifter, held |
| Lever up, down, left, right | `SelectUp`, `SelectDown`, `SelectLeft`, `SelectRight` | buttons | The shifter's four switches themselves |
| Card | `EntryKey` | button | Presents the e-Amusement card, or takes it away |
| Service, test, coin | `P1_Service`, `Test`, `P1_Coin` | buttons | Service, test menu, coin |

Read through the Konami ACIO boards windowsloader plays: HBHI (`libacio.dll`), HGTH (`libacioEx.dll`) and the
ICCA card reader, whose keypad is the PC's numeric keypad. No keys of its own.

**Force feedback**: computed by the game. No option of its own: the general settings apply.

**Link**

- Local: up to 4 cabinets, matching by UDP broadcast 5836, then TCP. The CABINET ID is kept at this cabinet's
  number whatever the test menu says (two equal ones give ERROR 5-1551). Choose the in-store battle (MATCHING
  LOCAL AREA) on each. Either DLL serves any cabinet. No start order known to be needed. Checked with two
  cabinets.
- Online: none. e-Amusement stays offline: its start error 5-2002 is read as no error and the game starts.

**Lamps and outputs**: the HBHI board's, as its LAMP CHECK names them: `LampView1` (`lamp6`), `Lamp3D` (the 3D/2D
button, `lamp7`), `LampFrontRed`, `LampFrontGreen`, `LampFrontBlue` (`lamp0` to `lamp2`), 1 from half the
brightness on, and their brightness, `brightView1` to `brightFrontBlue` (0 to 255). `lamp<n>` is 1 at any
brightness; `lamp4` lights with ALL only, for what is not known. The LED board (HDXS) is absent.

**Known limits**

- The e-Amusement card has one fixed number, and without a server nothing is kept on it.
- A damaged calibration in the game's `rfs.dat` is given to the game as a calibrated one.

### Thrill Drive 4: Crazy Streets (`td4`)

Konami PC, 2007, 32 bits, Direct3D 9, `td4.exe` (export version), 640x480, about 30 frames/s.
It plays, but the race can freeze (see the limits). Checked on cabinets: races and the force feedback. The
other program of the game's folder, `td4_go.exe`, is not supported.

**Native resolution**: 640x480.

**Own options** (`[Game.td4]`)

None.

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis (0..65535, centre 32767) | Steers, moves in the menus |
| Accelerator | `P1_Gas` | pedal (0..65535) | Accelerator |
| Brake | `P1_Brake` | pedal (0..65535) | Brake |
| Start | `P1_Start` | button | Start; nitro in a race; confirms in the test menu |
| Shift up, shift down | `GearUp`, `GearDown` | buttons | Shift lever; move in the test menu |
| View | `ViewChange` | button | View |
| Service, test, coin | `P1_Service`, `Test`, `P1_Coin` | buttons | Service, test menu, coin |

Read through the Konami ACIO board "PJEI" (`libacio.dll`), whose functions windowsloader answers, with the
axes fitted to the game's own calibration. No keys of its own.

**Force feedback**: a force and a vibration computed by the game. No force reaches the wheel during the calibration at the
start (about 40 s). No option of its own: the general settings apply.

**Link**

None supported. The game has its own network code, not examined.

**Lamps and outputs**: the PJEI board's 8 lamps, `lamp0` to `lamp7`, with `LampStart` (`lamp2`); the attract mode lights 0, 1, 3 and 4.

**Known limits**

- The race can freeze: the picture is still drawn and the controls still answer, but the cars no longer move.
  Seen on one cabinet, shortly after the start; the cause is not known.
- The card reader is present, but no card can be put in. The moving seat's board (D44S) is absent.
- Where Windows no longer has the I3DL2 reverberation, the "Waves" one takes its place.

## Raw Thrills

### What the Raw Thrills games share

**Program.** The eleven games all run a 32-bit program named `sdaemon.exe`. windowsloader tells them apart by
the program's CRC-32, and checks the bytes of the places it changes: a build it does not know runs without
emulation, and the log says so. `D:\` (audits, settings, calibration, best times) is the game's folder. When a
game reboots its cabinet to take new settings, it ends and the launcher starts it again (three times at most).
A calibration left by another loader may have to be made again in the test menu.

**I/O boards.** No real board is opened; each game gets its inputs in its own way:

- JAMMA USB board, its 4-byte reports given every 4 ms to the game's parser: The Fast and the Furious, Drift,
  Super Bikes, Nicktoons. H2Overdrive has the same board as an object of the game.
- H2O USB board, through the game's `SetControl` function: SuperCars, SnoCross. In Super Bikes 2, the inputs
  are written in the game's own tables.
- RIO board (USB, VID 0C70, PID 0780, behind `libusb0.dll`): Cars, Batman.
- Dirty Drivin': its developer keyboard and its coin callback.

The cabinet's 12-key keypad is the PC's numeric keypad: 0 to 9, `.` or `*` for `*`, `+` or Enter for `#`. In
`controls.ini`, `Test`, `P1_Coin`, `P1_Start` and `P1_Service` are in `[Common]`, the other keys in
`[Driving]`; a `[Driving.<short name>]` section, absent by default, replaces them for one game. Where a game
has a 4-position gear lever, GearUp and GearDown move a position kept by windowsloader, first gear at the
start.

**Force feedback.** Computed by each game that has a motor. These games have no force option of their own: the
strength, the direction and the gain are the general ones (`FFB_Strength`, `FFB_Invert`, `FFB_GAIN_CONSTANT`). The Fast and the
Furious, Drift and SuperCars can add effects from their car's physics (`FFB_PHYSICS`, see their sheets; the spring,
the damper and the vibration then use `FFB_GAIN_SPRING`, `FFB_GAIN_DAMPER`, `FFB_GAIN_SINE`).

**Link.** Up to 8 cabinets. Put the same `LINK = address,address` line in
each PC's `[Game.<short name>]` section, cabinet 1 first, or `LINK = AUTO`: the cabinets find each other by a
broadcast on UDP 50765 and take the free numbers. `LINK_WAIT` (2500 ms) and `LINK_NET` (the network card's
network) adjust AUTO. `LINK` is set in the file only, except for Dirty Drivin'. `CABINET = 0` finds the number
from the PC's address; 1 to 8 sets it. `LINK` empty or `OFF`: alone. The games use UDP broadcasts, sent by
windowsloader to the PCs of `LINK` only; the firewall must let the game in. The ports given below are those
seen in the link's logs; others may exist. All eleven games were played with two linked cabinets.

**Aime card profiles** (The Fast and the Furious, Drift, SuperCars, Dirty Drivin', Batman). These games open
a player's profile by a PIN typed on the keypad. Here an Aime card takes its place: `P1_Card` (Insert) puts
the emulated card on the reader, or `CARD_READER` names a real one. windowsloader makes an 8-digit PIN from
the card's number and types it when the game accepts one; the card waits 60 s for that. The profile stays in
the game's files; with `ARCSERVER = host:port` it is also taken from ArcServer when the card is put, and sent
back each time the game writes it. ArcServer brings the same profile on every cabinet; no rankings, no online
race. A profile that could not be sent is tried again every 30 s, and when the card is next put if the game was
closed before; played elsewhere meanwhile, the server's is used. Checked on a PC; on a cabinet, not known.

**Not recorded as checked**: the settings menu (Tab) over these games, except Batman.

### The Fast and the Furious (`fnf`)

Raw Thrills PC, 2004 (built 2006), 32 bits, Direct3D 8, `sdaemon.exe` (CRC-32 `9AEBF60F`). Plays. On a
cabinet: solo race, linked race, every input in the game's switch test (simulated inputs).

**Native resolution**: 640x480.

**Internal resolution and wide screen**: the Tab menu's Internal resolution (`[Display] WIDTH`, `HEIGHT`) draws the game larger while it keeps its own size: the frames are made at that size by the Direct3D 8 layer, its 2D (menus, HUD) placed in them, at the game's shape (4:3; a wider size falls back to its shape). With the aspect ratio 16:9 or 21:9 (`[Display] ASPECT_RATIO`, taken at the next start): the game drawn at that shape (the internal resolution's height, the screen's when none is set; 21:9 the size's own shape when wider than 2.2:1, such as 3440x1440), the menus and loading screens at the game's shape in the middle with black bars, the race shows more on the sides (Hor+), from the start's countdown to the finish (its demo's too; its results, drawn over the race it keeps drawing behind them, at the game's shape), and the HUD's left and right pieces move out to the screen's edges. Tested at 1920x1440, 2560x1440 and 3440x1440.

**Own options** (`[Game.fnf]`)

| Option | Values (default) | What it does |
|---|---|---|
| `LINK` | addresses, `AUTO`, `OFF` (empty) | The linked cabinets; in the file only |
| `CABINET` | 0 to 8 (0) | This cabinet's number; 0: found from `LINK` |
| `AIME_ACCESS_CODE` | 20 digits (empty) | The emulated Aime card's number |
| Card reader: `CARD_READER`, `CARD_READER_DEVICE` | `EMULATED`, `PCSC`, `PN532`, `SEGA`, `PICO` (`EMULATED`); reader's name or port (empty) | The emulated card, or a real reader |
| `ARCSERVER` | host:port (empty) | The server that keeps the profiles; empty: this PC only |
| `FFB_PHYSICS` | `true`, `false` (`false`) | Physics force feedback: effects read from the car added to the game's force (see Force feedback) |
| `FFB_PHYSICS_STEERING`, `_DRIFT`, `_ROAD`, `_ENGINE`, `_KERBS`, `_IMPACTS` | 0 to 200 (100) | Each group of those effects' strength, in % |
| `FFB_PHYSICS_GAME` | 0 to 200 (100) | The game's own force kept with them, in % |
| `FIRST_GEAR` | `true`, `false` (`false`) | On the controls page: the lever in 1st at the game's start and at each race's start. Off, in neutral at the start, as on the cabinet |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0..255 (centre 128) | Steers |
| Accelerator | `P1_Gas` | pedal, 1..255 | Accelerates |
| Brake | `P1_Brake` | pedal, 1..255 | Brakes |
| Coin | `P1_Coin` | button | Coin 1 |
| Start | `P1_Start` | button | Start; chooses in the service menu |
| Service | `P1_Service` | button | Service; leaves the service menu |
| Test | `Test` | button | Opens the service menu |
| Handbrake | `Handbrake` | button | Handbrake switch |
| View1 | `ViewChange` | button | View 1 (changes the view); up in the service menu |
| Tunes | `MusicUp` | button | Music; leaves the service menu |
| GearUp | `GearUp` | button | Next gear (4-position lever, stepped, the gear kept; from neutral, the 1st); down in the service menu |
| GearDown | `GearDown` | button | Previous gear; up in the service menu |
| VolumeUp | `VolumeUp` | button | Moves in the service menu only |
| VolumeDown | `VolumeDown` | button | Moves in the service menu only |
| Button2 | `View2` | button | View 2 (the panel's button 2) |
| Button3 | `View3` | button | View 3 (the panel's button 3); down in the service menu |
| Card | `P1_Card` | button | Puts the emulated Aime card on the reader |
| Gear1 | `Gear1` | button | The lever in 1st while held (an H shifter: none held, neutral) |
| Gear2 | `Gear2` | button | The lever in 2nd |
| Gear3 | `Gear3` | button | The lever in 3rd |
| Gear4 | `Gear4` | button | The lever in 4th |

Read from the JAMMA USB board's reports (0x80 switches, 0xA0 pedals, 0xC0 wheel, buttons and gears, 0xE0 DIP
switches). The game's developer keyboard is off.

**Force feedback**: computed by the game, a centring of the wheel by its position, the same at any speed.
`FFB_PHYSICS` adds effects read from the player's car, in groups with a strength each (`FFB_PHYSICS_*`): steering,
drift, road, engine, kerbs, impacts and the game's own force. Off by default, not tried on a wheel yet.

**Link**: local: up to 8 cabinets, UDP 47916. The machine ID and the networking switch are the JAMMA board's
DIP switches (1 to 3 and 8), set from `CABINET`. Raced with two cabinets; with four on one PC, the four
players see each other, but a four-player race was not obtained. Online: ArcServer, for the card profiles
only.

**Lamps and outputs**: its JAMMA USB board's lamps, named in the menu as its Lamp Test names them: `lamp0` to `lamp4` are 1 Lamp, 2 Lamp, 3 Lamp (the view buttons 1 to 3), Tunes Lamp and Start Lamp, also sent as `LampView1`, `LampView2`, `LampView3`, `LampTunes`, `LampStart` (0 or 1). Checked on a PC only (attract mode and coin-up).

**Known limits**

- The force reaches the wheel; its direction was never checked.
- The volume buttons no longer change the game's volume outside the service menu: Windows' volume sets it.

### The Fast and the Furious Drift (`fnfdrift`)

Raw Thrills PC, 2007 (built 2010), 32 bits, Direct3D 8, `sdaemon.exe` (CRC-32 `8467C744`;
`8DB683D1`, another copy of the same program, its version.txt "Drift 3.03"). Plays. On a cabinet: solo race,
linked race, force feedback in the right direction, inputs in the switch test.

**Native resolution**: 640x480.

**Internal resolution and wide screen**: the Tab menu's Internal resolution (`[Display] WIDTH`, `HEIGHT`) draws the game larger while it keeps its own size: the frames are made at that size by the Direct3D 8 layer, its 2D (menus, HUD) placed in them, at the game's shape (4:3; a wider size falls back to its shape). With the aspect ratio 16:9 or 21:9 (`[Display] ASPECT_RATIO`, taken at the next start): the game drawn at that shape (the internal resolution's height, the screen's when none is set; 21:9 the size's own shape when wider than 2.2:1, such as 3440x1440), the menus and loading screens at the game's shape in the middle with black bars, the race shows more on the sides (Hor+), from the start's countdown to the finish (its demo's too; its results, drawn over the race it keeps drawing behind them, at the game's shape), and the HUD's left and right pieces move out to the screen's edges. Tested at 1920x1440, 2560x1440 and 3440x1440.

**Own options** (`[Game.fnfdrift]`)

| Option | Values (default) | What it does |
|---|---|---|
| `LINK` | addresses, `AUTO`, `OFF` (empty) | The linked cabinets; in the file only |
| `CABINET` | 0 to 8 (0) | This cabinet's number; 0: found from `LINK` |
| `AIME_ACCESS_CODE` | 20 digits (empty) | The emulated Aime card's number |
| Card reader: `CARD_READER`, `CARD_READER_DEVICE` | `EMULATED`, `PCSC`, `PN532`, `SEGA`, `PICO` (`EMULATED`); reader's name or port (empty) | The emulated card, or a real reader |
| `ARCSERVER` | host:port (empty) | The server that keeps the profiles; empty: this PC only |
| `FFB_PHYSICS` | `true`, `false` (`false`) | Physics force feedback: effects read from the car added to the game's force (see Force feedback) |
| `FFB_PHYSICS_STEERING`, `_DRIFT`, `_ROAD`, `_ENGINE`, `_KERBS`, `_IMPACTS` | 0 to 200 (100) | Each group of those effects' strength, in % |
| `FFB_PHYSICS_GAME` | 0 to 200 (100) | The game's own force kept with them, in % |
| `FIRST_GEAR` | `true`, `false` (`false`) | On the controls page: the lever in 1st at the game's start and at each race's start. Off, in neutral at the start, as on the cabinet |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0..255 (centre 128) | Steers |
| Accelerator | `P1_Gas` | pedal, 1..255 | Accelerates |
| Brake | `P1_Brake` | pedal, 1..255 | Brakes; past a third, also closes the brake switch |
| Coin | `P1_Coin` | button | Coin 1 |
| Start | `P1_Start` | button | Start; chooses in the service menu |
| Service | `P1_Service` | button | Service |
| Test | `Test` | button | Opens the service menu |
| Handbrake | `Handbrake` | button | Brake switch |
| View1 | `ViewChange` | button | View 1 (changes the view); up in the service menu |
| Tunes | `MusicUp` | button | Music |
| GearUp | `GearUp` | button | Next gear (stepped, the gear kept; from neutral, the 1st); down in the service menu |
| GearDown | `GearDown` | button | Previous gear; up in the service menu |
| VolumeUp | `VolumeUp` | button | Moves in the service menu only |
| VolumeDown | `VolumeDown` | button | Moves in the service menu only |
| Button2 | `View2` | button | View 2 (the panel's button 2) |
| Button3 | `View3` | button | View 3 (the panel's button 3); down in the service menu |
| Card | `P1_Card` | button | Puts the emulated Aime card on the reader |
| Gear1 | `Gear1` | button | The lever in 1st while held (an H shifter: none held, neutral) |
| Gear2 | `Gear2` | button | The lever in 2nd |
| Gear3 | `Gear3` | button | The lever in 3rd |
| Gear4 | `Gear4` | button | The lever in 4th |

Read from the JAMMA USB board's reports. The lever has 4 positions, as on the cabinet (the program's `-6speed` switch, not used
by the cabinet, is not supported).

**Force feedback**: computed by the game, a centring of the wheel by its position, the same at any speed.
`FFB_PHYSICS` adds effects read from the player's car, in groups with a strength each (`FFB_PHYSICS_*`): steering,
drift, road, engine, kerbs, impacts and the game's own force. Off by default, not tried on a wheel yet.
Drift 3.09 (CRC 0xCD0B374B) reads its car elsewhere: no physics force feedback.

**Link**: local: up to 8 cabinets, UDP 46948 (4370 is opened too). The machine ID and the networking switch
are the JAMMA board's DIP switches, set from `CABINET`; windowsloader puts back their reading, removed in the
known copy. Raced with two cabinets. Online: ArcServer, for the card profiles only.

**Lamps and outputs**: its JAMMA USB board's lamps, named in the menu as its Lamp Test names them: `lamp0` to `lamp4` are View1, View2, View3, Start and Music Lamp, also sent as `LampView1`, `LampView2`, `LampView3`, `LampStart`, `LampTunes` (0 or 1). Its LED Test (speedometer, brake, tailpipe) drives nothing the game reads: no LEDs exported. Checked on a PC only.

**Known limits**

- The game's screen is always made 640x480, the size its menus are drawn for, then scaled.
- The calibration left in the known copy by another loader (wheel and accelerator) must be made again in the
  test menu (Calibration).
- 53 images a second measured in 1920x1080 on an i5-4590: the game's own computing.

### The Fast and the Furious Super Bikes (`fnfsb`)

Raw Thrills PC, 2006 (built 2010), 32 bits, Direct3D 8, `sdaemon.exe` (CRC-32 `25ED956B`). A motorbike game.
Plays. On a cabinet: solo race, linked race, inputs in the switch test.

**Native resolution**: 640x480.

**Own options** (`[Game.fnfsb]`)

| Option | Values (default) | What it does |
|---|---|---|
| `LINK` | addresses, `AUTO`, `OFF` (empty) | The linked cabinets; in the file only |
| `CABINET` | 0 to 8 (0) | This cabinet's number; 0: found from `LINK` |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | handlebar axis, 0..255 (centre 128) | Steers |
| Accelerator | `P1_Gas` | throttle, 1..255 | Accelerates |
| Brake | `P1_Brake` | analog brake, 1..255 | Brakes; past a third, also closes the brake switch |
| Coin | `P1_Coin` | button | Coin 1 |
| Start | `P1_Start` | button | Start |
| Service | `P1_Service` | button | Service; leaves the service menu |
| Test | `Test` | button | Opens the service menu |
| Handbrake | `Handbrake` | button | Brake switch |
| View | `ViewChange` | button | Changes the view; up in the service menu |
| Tunes | `MusicUp` | button | Music; down in the service menu |
| GearUp | `GearUp` | button | SHIFT, next gear; down in the service menu |
| GearDown | `GearDown` | button | Previous gear in a race, the brake switch elsewhere; up in the service menu |
| VolumeUp | `VolumeUp` | button | Moves in the service menu only |
| VolumeDown | `VolumeDown` | button | Moves in the service menu only |
| Button2 | `View2` | button | The panel's button 2 |
| Button3 | `View3` | button | The panel's button 3 |
| Card | `P1_Card` | button | In the table, no effect: no card profile in this game |

Read from the JAMMA USB board's reports. In a race, GearDown drives an input made from a key of the game's
developer keyboard (0x1006), which its switch test does not show.

**Force feedback**: none.

**Link**: local: up to 8 cabinets, UDP 46948 (4370 is opened too). The machine ID and the networking switch
are the JAMMA board's DIP switches, set from `CABINET` (also in the byte the known copy writes by itself at
its start). Raced with two cabinets. Online: none.

**Lamps and outputs**: none exported.

**Known limits**

- One crash seen while a track loaded (`sdaemon.exe+0x74391`: the track's route object is null). Not
  reproduced in 12 starts; cause unknown.
- 53 images a second measured in 1920x1080 on an i5-4590; 60 on another cabinet.

### The Fast and the Furious Super Bikes 2 (`fnfsb2`)

Raw Thrills PC, 2010, 32 bits, Direct3D 8, `sdaemon.exe` (CRC-32 `66E8AD40`). A motorbike game. Plays. On a
cabinet: solo race, linked race, inputs in the switch test, LED bars.

**Native resolution**: 1366x768.

**Own options** (`[Game.fnfsb2]`)

| Option | Values (default) | What it does |
|---|---|---|
| `LINK` | addresses, `AUTO`, `OFF` (empty) | The linked cabinets; in the file only |
| `CABINET` | 0 to 8 (0) | This cabinet's number; 0: found from `LINK` |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | handlebar axis, 0..255 (centre 128) | Steers |
| Accelerator | `P1_Gas` | throttle, 1..255 | Accelerates |
| Brake | `P1_Brake` | analog brake, 1..255 | Brakes; past a third, also closes the brake switch |
| Coin | `P1_Coin` | button | Coin 1 |
| Start | `P1_Start` | button | Start |
| Service | `P1_Service` | button | Service |
| Test | `Test` | button | Opens the service menu |
| View | `ViewChange` | button | Changes the view |
| Tunes | `MusicUp` | button | Music |
| GearUp | `GearUp` | button | SHIFT, next gear; down in the service menu |
| GearDown | `GearDown` | button | Previous gear; up in the service menu |
| Handbrake | `Handbrake` | button | Brake switch |
| VolumeUp | `VolumeUp` | button | Up, in the service menu only |
| VolumeDown | `VolumeDown` | button | Down, in the service menu only |

The cabinet has an H2O USB board; here windowsloader replaces the game's input poll and writes its tables (a
byte per key, a value per axis). GearDown is the Down key of the game's developer keyboard.

**Force feedback**: none.

**Link**: local: up to 8 cabinets, UDP 46348. The machine ID ("Current Machine ID") and "Network enabled" of
the game's `prefs` file are read as `CABINET` gives them, the file left as it is. Raced with two cabinets.
Online: none.

**Lamps and outputs**: its serial LED board is emulated. `lamp0` to `lamp15` are the lights, also sent as
0-255 values: `start_lamp`, `light1`, `view_lamp`, `light3`, `plate`, `tunes_lamp`, `leader`, `top1` to
`top3`, `dash1`, `sub1` to `sub3`, `dash2`, `dash3`. `lamp16` to `lamp19` are the LED bars, with their share
of LEDs lit (0-255): `speedo` (48 LEDs), `brake` (32), `tailpipe1` and `tailpipe2` (16 each). Lit or not, the
lights from half their brightness on, the bars as soon as one LED is lit: `LampStart`, `LampView1`, `LampPlate`, `LampTunes`, `LampLeader`, `LampTop1` to `LampTop3`, `LampDash1` to
`LampDash3`, `LampSub1` to `LampSub3`, `LampSpeedo`, `LampBrake`, `LampTailpipe1`, `LampTailpipe2`.

**Known limits**

- The 16 lights, in the attract mode and the race, were checked on a PC only; the LED bars on a cabinet.
- What `light1` and `light3` are is not known.
- The handlebar's calibration left by another loader must be made again in the test menu.
- 50 images a second measured in 1920x1080 on an i5-4590 (the game's own computing); 60 on another cabinet.

### The Fast and the Furious SuperCars (`fnfsc`)

Raw Thrills PC, 2010 (2014 build), 32 bits, Direct3D 8, `sdaemon.exe` (CRC-32 `B01B9D7D`). Plays. On a
cabinet: solo race, linked race, inputs in the switch test.

**Native resolution**: 1360x768.

**Internal resolution and wide screen**: the Tab menu's Internal resolution (`[Display] WIDTH`, `HEIGHT`) draws the game larger while it keeps its own size: the frames are made at that size by the Direct3D 8 layer, its 2D (menus, HUD) placed in them, at the game's shape (16:9; a wider size falls back to its shape). With the aspect ratio 16:9 or 21:9 (`[Display] ASPECT_RATIO`, taken at the next start): the game drawn at that shape (the internal resolution's height, the screen's when none is set; 21:9 the size's own shape when wider than 2.2:1, such as 3440x1440), the menus and loading screens at the game's shape in the middle with black bars, the race shows more on the sides (Hor+), from the start's countdown to the finish (its demo's too), and the HUD's left and right pieces move out to the screen's edges. Tested at 1920x1440, 2560x1440 and 3440x1440. Its `-stretch` device, 1920x1080 with the picture in its top left corner, is then made at the picture's size; a `-res` argument of its own leaves the size to the game.

**Own options** (`[Game.fnfsc]`)

| Option | Values (default) | What it does |
|---|---|---|
| `LINK` | addresses, `AUTO`, `OFF` (empty) | The linked cabinets; in the file only |
| `CABINET` | 0 to 8 (0) | This cabinet's number; 0: found from `LINK` |
| `AIME_ACCESS_CODE` | 20 digits (empty) | The emulated Aime card's number |
| Card reader: `CARD_READER`, `CARD_READER_DEVICE` | `EMULATED`, `PCSC`, `PN532`, `SEGA`, `PICO` (`EMULATED`); reader's name or port (empty) | The emulated card, or a real reader |
| `ARCSERVER` | host:port (empty) | The server that keeps the profiles; empty: this PC only |
| `FFB_PHYSICS` | `true`, `false` (`false`) | Physics force feedback: effects read from the car added to the game's force (see Force feedback) |
| `FFB_PHYSICS_STEERING`, `_DRIFT`, `_ROAD`, `_ENGINE`, `_KERBS`, `_IMPACTS` | 0 to 200 (100) | Each group of those effects' strength, in % |
| `FFB_PHYSICS_GAME` | 0 to 200 (100) | The game's own force kept with them, in % |
| `FIRST_GEAR` | `true`, `false` (`false`) | On the controls page: the lever in 1st at the game's start and at each race's start. Off, in neutral at the start, as on the cabinet |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0..4095 (centre 2048) | Steers |
| Accelerator | `P1_Gas` | pedal, 1..4095 | Accelerates |
| Brake | `P1_Brake` | pedal, 1..4095 | Brakes; past a third, also closes the brake switch |
| Coin | `P1_Coin` | button | Coin 1 |
| Start | `P1_Start` | button | Start |
| Service | `P1_Service` | button | Service |
| Test | `Test` | button | Opens the service menu |
| View1 | `ViewChange` | button | View 1 (button 1, changes the view) |
| Button2 | `Nitro` | button | View 2 (the panel's button 2) |
| Music | `MusicUp` | button | MUSIC |
| Button3 | `View3` | button | View 3 (the panel's button 3) |
| Handbrake | `Handbrake` | button | Brake switch |
| GearUp | `GearUp` | button | Next gear (4-position lever, stepped, the gear kept; from neutral, the 1st) |
| GearDown | `GearDown` | button | Previous gear |
| VolumeUp | `VolumeUp` | button | Volume up |
| VolumeDown | `VolumeDown` | button | Volume down |
| Card | `P1_Card` | button | Puts the emulated Aime card on the reader |
| Gear1 | `Gear1` | button | The lever in 1st while held (an H shifter: none held, neutral) |
| Gear2 | `Gear2` | button | The lever in 2nd |
| Gear3 | `Gear3` | button | The lever in 3rd |
| Gear4 | `Gear4` | button | The lever in 4th |

Given every 4 ms to the game's `SetControl(code, value)` function, in place of its H2O USB board.

**Force feedback**: computed by the game, a centring of the wheel by its position, the same at any speed.
`FFB_PHYSICS` adds effects read from the player's car, in groups with a strength each (`FFB_PHYSICS_*`): steering,
drift, road, engine, kerbs, impacts and the game's own force. Off by default, not tried on a wheel yet.

**Link**: local: up to 8 cabinets, UDP 46948. "Current Machine ID" and "Network enabled" of the game's `prefs`
file are read as `CABINET` gives them, the file left as it is. One cabinet starts, the others join on "JOIN IN
NOW!". Raced with two cabinets, and with four on one PC. Online: ArcServer, for the card profiles only.

**Lamps and outputs**: its lights, given to the H2O board through `SetControl` (a mask and each light's brightness), named in the menu as its Lamp Test names them: `lamp0` to `lamp15` are View1, View2, View3, Start, Music, Top Lights 1-3, Leader, Seat, Pedestal 1-3, Top Speaker, Keypad and Seatback. Each is also sent as `LampView1`, `LampView2`, `LampView3`, `LampStart`, `LampTunes`, `LampTop1` to `LampTop3`, `LampLeader`, `LampSeat`, `LampPedestal1` to `LampPedestal3`, `LampTopSpeaker`, `LampKeypad`, `LampSeatback` (0 or 1: 1 from half its brightness on, as Super Bikes 2's; `LampLeader` at any brightness, lit up to 48 of 255 only in the Lamp Test and the demo; `LampPedestal3` stays 0 on the Lamp Test's Pedestal line, which lights it at 64, the demo and the race going up to 255), and its brightness as `brightView1` … `brightSeatback` (0 to 255). Its tachometer and speedometer LEDs (the serial LED display) are not exported yet. The values compared with the Lamp Test on a cabinet's PC, line by line.

**Known limits**

- The force reaches the wheel; its direction was never checked.

### Nicktoons Nitro Racing (`nicktoons`)

Raw Thrills PC, 2009, 32 bits, Direct3D 8, `sdaemon.exe` (CRC-32 `EC2F7B39`). A kart game. Plays, once the
wheel is calibrated in the test menu at the first start. On a cabinet: solo race, linked race, inputs in the
switch test. Its 3DNow! calculations, which today's processors lack, are translated to SSE2; its HASP key
check is answered.

**Native resolution**: 640x480.

**Own options** (`[Game.nicktoons]`)

| Option | Values (default) | What it does |
|---|---|---|
| `LINK` | addresses, `AUTO`, `OFF` (empty) | The linked cabinets; in the file only |
| `CABINET` | 0 to 8 (0) | This cabinet's number; 0: found from `LINK` |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0..255 (centre 128) | Steers |
| Accelerator | `P1_Gas` | pedal, 1..255 | Accelerates |
| Brake | `P1_Brake` | pedal, 1..255 | Brakes |
| Coin | `P1_Coin` | button | Coin 1 |
| Start | `P1_Start` | button | Start |
| Service | `P1_Service` | button | Service |
| Test | `Test` | button | Opens the service menu |
| View | `ViewChange` | button | Changes the view |
| VolumeUp | `VolumeUp` | button | Volume up |
| VolumeDown | `VolumeDown` | button | Volume down |
| Card | `P1_Card` | button | In the table, no effect: no card profile in this game |

Read from the JAMMA USB board's reports.

**Force feedback**: computed by the game. No option of its own: the general settings apply.

**Link**: local: up to 8 cabinets, UDP 46948. The machine ID and the networking switch are the JAMMA board's
DIP switches, set from `CABINET`; the game may restart once to take them. Raced with two cabinets. Online:
none.

**Lamps and outputs**: none exported (what the game sends to its board is accepted and dropped).

**Known limits**

- The force feedback is only partly checked; its direction on a real wheel is not known.
- 53 images a second measured in 1920x1080 on an i5-4590; 60 on another cabinet.

### H2Overdrive (`h2overdrive`)

Raw Thrills PC, 2009 (2010 build), 32 bits, Direct3D 9, `sdaemon.exe` (CRC-32 `30E58AB0`). A boat game. Plays,
once the throttle lever is calibrated at the first start (forward: accelerator, back: brake, then the middle;
Boost confirms each step). On a cabinet: solo race, linked race, inputs in the switch test.

**Native resolution**: 1360x768.

**Own options** (`[Game.h2overdrive]`)

| Option | Values (default) | What it does |
|---|---|---|
| `LINK` | addresses, `AUTO`, `OFF` (empty) | The linked cabinets; in the file only |
| `CABINET` | 0 to 8 (0) | This cabinet's number; 0: found from `LINK` |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0..255 (centre 128) | Steers |
| Accelerator | `P1_Gas` | pedal, 0..255 | Pushes the throttle lever forward (128 to 255) |
| Brake | `P1_Brake` | pedal, 1..255 | Pulls the throttle lever back, into reverse (128 to 0) |
| Coin | `P1_Coin` | button | Coin 1 |
| Start | `P1_Start` | button | Start, and the boost in a race |
| Service | `P1_Service` | button | Service; leaves the calibration's first screen |
| Test | `Test` | button | Held 2 s, opens the test menu |
| View | `ViewChange` | button | Changes the view |
| View2 | `View2` | button | Second view input |
| View3 | `View3` | button | Third view input |
| Boost | `Nitro` | button | The same input as Start |
| VolumeUp | `VolumeUp` | button | Volume up |
| VolumeDown | `VolumeDown` | button | Volume down |

Both pedals make one throttle lever, at rest in the middle. They are read from the JAMMA USB board's reports,
given at each poll of the game's board object. Its PortTalk driver is emulated.

**Force feedback**: a force and a centring spring computed by the game. `FFB_GAIN_SPRING` adjusts the spring.

**Link**: local: up to 8 cabinets, UDP 9084 and 9096. The game expects player k at 192.168.1.(10 + k):
windowsloader translates these addresses to `LINK`'s PCs, whatever their real ones. The player number comes
from `CABINET`, and the PC's network card settings are left alone. Raced with two cabinets. Online: none.

**Lamps and outputs**: none exported.

**Known limits**

- The force feedback is only partly checked; its direction on a real wheel is not known.
- In its test page, View2 and View3 light the same VIEW as View.

### Dirty Drivin' (`dirtydrivin`)

Raw Thrills PC, 2011 (build 1.14), 32 bits, Direct3D 9, `sdaemon.exe` started with
`-WinPC -Windowed -r 1360x768` (CRC-32 `A933D4E5`; `2163043D`, another copy of the same program). Plays; its
loading takes 2 to 3 minutes. On a cabinet: solo race, linked race, force feedback received, coins and keypad.

**Native resolution**: 1360x768.

**Own options** (`[Game.dirtydrivin]`)

| Option | Values (default) | What it does |
|---|---|---|
| `VIRTUAL_DISPLAY` | size, `AUTO`, `OFF` (`1360x768`) | The screen told to the game, then scaled to the real one; its menus are drawn for this size |
| `AUTO_GAS` | `true`, `false` (`false`) | On: the truck drives by itself after 10 s without the accelerator, as on the cabinet (Auto Gas in the service menu) |
| `FFB_RUMBLE` | 0 to 200 % (100) | This game's vibrations, the force aside; 100: as the cabinet's. A strong wheel may want less |
| `LINK` | addresses, `AUTO`, `OFF` (empty) | The linked cabinets; also on the options page |
| `CABINET` | 0 to 8 (0) | This cabinet's number; 0: found from `LINK` |
| `AIME_ACCESS_CODE` | 20 digits (empty) | The emulated Aime card's number |
| Card reader: `CARD_READER`, `CARD_READER_DEVICE` | `EMULATED`, `PCSC`, `PN532`, `SEGA`, `PICO` (`EMULATED`); reader's name or port (empty) | The emulated card, or a real reader |
| `ARCSERVER` | host:port (empty) | The server that keeps the profiles; empty: this PC only |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, -1000..1000 (centre 0) | Steers |
| Accelerator | `P1_Gas` | pedal, 0..1000 | Accelerates |
| Brake | `P1_Brake` | pedal, 0..1000 | Brakes; held once stopped, reverses. The original cabinet has no brake: up to 20261220-3 it did nothing |
| Coin | `P1_Coin` | button | Coin 1 |
| Start | `P1_Start` | button | Start, as the crank pulled |
| Service | `P1_Service` | button | Service |
| Test | `Test` | button | Held 2 s, opens the service menu |
| View | `ViewChange` | button | Changes the view |
| Crank | `Nitro` | button | The crank pulled (CRANK BACKWARD), as Start |
| VolumeUp | `VolumeUp` | button | Up, in the service menu only |
| VolumeDown | `VolumeDown` | button | Down, in the service menu only |
| Card | `P1_Card` | button | Puts the emulated Aime card on the reader |
| ShiftUp | `GearUp` | button | The lever pulled back: the crank pulled; down in the service menu |
| ShiftDown | `GearDown` | button | The lever pushed: up, in the service menu only |

windowsloader writes the steering, throttle and brake values of the game's developer keyboard, gives it Space and V
for Start, the crank and View, and calls its coin function. Of the PC's keyboard, the game itself still reads
only the numeric keypad and Enter.

**Force feedback**: computed by the game, at the strength of its service menu (80 % from the factory).
`FFB_RUMBLE` sets its vibrations; `FFB_GAIN_CONSTANT` and `FFB_GAIN_SINE` adjust the force and the vibrations of every
game. Up to 20261220-3 the vibrations were not played. With no wheel on the ground the game plays one on purpose, its
engine's. It brings the force in over 3 s at the race's start; up to 20261220-3 the wheel was pushed hard to the left
for about 0.3 s there.

**Link**: local: up to 8 cabinets, UDP 9000 and 9000 + the cabinet's number. `CABINET`, or the number found by
`AUTO`, becomes the game's `Network.MachineId` (1 to 8), whatever `LocalSettings.txt` says, the file left as
it is; alone, 0 closes its network. Raced with two cabinets; `LINK = AUTO` was checked on one PC only. Online:
ArcServer, for the card profiles only.

**Lamps and outputs**: its cabinet's lights, by the names of its Cabinet Light Test: `lamp0` to `lamp20` are Left
Indicator 1-4, Right Indicator 1-4, Fog Light 1-4, Speaker 1-3, Large Dials, View Button, Small Dial R, Small Dial L,
Base and Extra. Each is also sent as `LampLeft1` to `LampLeft4`, `LampRight1` to `LampRight4`, `LampFog1` to
`LampFog4`, `LampSpeaker1` to `LampSpeaker3`, `LampLargeDials`, `LampView1`, `LampSmallDialR`, `LampSmallDialL`,
`LampBase`, `LampExtra` (0 or 1: 1 from half the brightness on; the fog lights at any, the operator sets theirs),
where `lamp<n>` is 1 at any brightness. The first sixteen have their brightness too, `brightLeft1` …
`brightLargeDials` (0 to 255). The cabinet has no Start light: the crank starts.

**Known limits**

- CRANK FORWARD is not available: only the cabinet's own board gives it.
- A `d3d9.dll` left in its folder by another loader is ignored; its picture is drawn without multisampling.
- Up to 20261220-3, started from a front end, its picture was often 680x384 instead of 1360x768, its texts twice too
  large.

### Cars (`cars`)

Raw Thrills PC, 2012, 32 bits, Direct3D 9, `sdaemon.exe` (CRC-32 `E0444E25`). Plays, once calibrated at the
first start. On a cabinet: solo race, linked race, inputs in the switch test, intro videos. Its HASP key is
answered.

**Native resolution**: 1360x768.

**Own options** (`[Game.cars]`)

| Option | Values (default) | What it does |
|---|---|---|
| `LINK` | addresses, `AUTO`, `OFF` (empty) | The linked cabinets; in the file only |
| `CABINET` | 0 to 8 (0) | This cabinet's number; 0: found from `LINK` |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0..4095 (centre 2048) | Steers |
| Accelerator | `P1_Gas` | pedal, 0..4095 | Accelerates |
| Brake | `P1_Brake` | pedal, 0..4095 | Brakes; past a third, also closes the brake pedal's switch |
| Coin | `P1_Coin` | button | Coin 1 |
| Start | `P1_Start` | button | Start |
| Service | `P1_Service` | button | Service |
| Test | `Test` | button | Opens the test menu |
| VolumeUp | `VolumeUp` | button | Volume up |
| VolumeDown | `VolumeDown` | button | Volume down |
| View | `ViewChange` | button | In the table, no effect: its switch test has no view button |
| Jump | `Action` | button | Jumps |
| Flip | `Nitro` | button | Flips |
| Chatter | `Overtake` | button | Chatter |

Read from the RIO board's USB packets: switches as 4-bit change counters, axes on 12 bits.

**Force feedback**: computed by the game. The known copies have the wheel's effects off; windowsloader turns them on. The force
comes only while the player drives. No option of its own: the general settings apply.

**Link**: local: up to 8 cabinets, UDP 46332. `STG_NETWORK_ENABLED` is read as 1 and `STG_NETWORK_ID` as
`CABINET` - 1 in the game's `save_settings.txt`, the file left as it is. Raced with two cabinets. Online:
none.

**Lamps and outputs**: none exported (what the game sends to its board is accepted and dropped).

**Known limits**

- The test menu's Steering Wheel Test is only felt as a short kick: the page sets its force once, and the game's own
  centring force replaces it within 10 ms. The race's force is not concerned.
- Without gas at the start of a race, the game drives by itself until the pedal is pressed again: its own
  behaviour. The force comes only while the player drives.
- The direction of the force on a real wheel is not known.

### Batman (`batman`)

Raw Thrills PC, 2013, 32 bits, Direct3D 11, `sdaemon.exe` (CRC-32 `0F66E24E`). Plays. On a cabinet: a mission
with its race, linked play, force feedback, inputs in the switch test. The check of the cabinet's HASP key is
answered.

**Native resolution**: 1360x768.

**Own options** (`[Game.batman]`)

| Option | Values (default) | What it does |
|---|---|---|
| `VIRTUAL_DISPLAY` | size, `AUTO`, `OFF` (`1360x768`) | The screen told to the game, then scaled to the real one; it always draws at this size |
| `LINK` | addresses, `AUTO`, `OFF` (empty) | The linked cabinets; in the file only |
| `CABINET` | 0 to 8 (0) | This cabinet's number; 0: found from `LINK` |
| `AIME_ACCESS_CODE` | 20 digits (empty) | The emulated Aime card's number |
| Card reader: `CARD_READER`, `CARD_READER_DEVICE` | `EMULATED`, `PCSC`, `PN532`, `SEGA`, `PICO` (`EMULATED`); reader's name or port (empty) | The emulated card, or a real reader |
| `ARCSERVER` | host:port (empty) | The server that keeps the profiles; empty: this PC only |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0..4095 (centre 2048) | Steers |
| Accelerator | `P1_Gas` | pedal, 0..4095 | Accelerates |
| Brake | `P1_Brake` | pedal, 0..4095 | Brakes; past a third, also closes the brake button |
| Coin | `P1_Coin` | button | Coin 1 |
| Start | `P1_Start` | button | Start |
| Service | `P1_Service` | button | Service |
| Test | `Test` | button | Opens the test menu |
| VolumeUp | `VolumeUp` | button | Volume up |
| VolumeDown | `VolumeDown` | button | Volume down |
| Fire | `Action` | button | Fires |
| View | `ViewChange` | button | Changes the view |
| Handbrake | `Handbrake` | button | The brake button |
| Card | `P1_Card` | button | Puts the emulated Aime card on the reader |

Read from the RIO board's USB packets, the keypad too.

**Force feedback**: computed by the game. Found good on a cabinet. No option of its own: the general settings apply.

**Link**: local: up to 8 cabinets, UDP 9000. windowsloader sets no machine number in this game: how it tells
the cabinets apart is not known. Played with two cabinets: each shows the other's Batmobile with the RIVAL
label, and its score. Online: ArcServer, for the card profiles only.

**Lamps and outputs**: none exported (what the game sends to its board is accepted and dropped).

**Known limits**

- The game sets Windows' general volume from its test menu's: windowsloader applies it to the game's own
  volume in the mixer instead (checked on cabinets).
- On a screen whose modes lack 1360x768 (CRT Emudriver), the picture only filled the top left corner: up to 20261219-4,
  and still in 20261219-5 when `VIRTUAL_DISPLAY` is `OFF` or the screen's own size. With `1360x768`, the default, a user
  confirms the picture whole on such a screen. Corrected since for any value, checked with a test program.

### Winter X Games SnoCross (`snocross`)

Raw Thrills PC, 2022 (build 1.58), 32 bits, Direct3D 8, `sdaemon.exe` (CRC-32 `873E033B`). A snowmobile game.
Plays. On a cabinet: solo race, linked race, inputs in the switch test. The launcher runs it from a copy of
its program, kept in the write folder, that may use more than 2 GB: its textures did not load otherwise.

**Native resolution**: 1366x768.

**Own options** (`[Game.snocross]`)

| Option | Values (default) | What it does |
|---|---|---|
| `LINK` | addresses, `AUTO`, `OFF` (empty) | The linked cabinets; in the file only |
| `CABINET` | 0 to 8 (0) | This cabinet's number; 0: found from `LINK` |

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Handlebar | `P1_Steer` | handlebar axis, 0..4095 (centre 2048) | Steers |
| Throttle | `P1_Gas` | throttle, 1..4095 | Accelerates |
| Brake | `P1_Brake` | analog brake, 1..4095 | Brakes |
| Coin | `P1_Coin` | button | Coin 1 |
| Start | `P1_Start` | button | Start |
| Service | `P1_Service` | button | Service |
| Test | `Test` | button | Opens the test menu |
| View | `ViewChange` | button | Changes the view |
| Snowballs | `Action` | button | SNOWBALL |
| Nitro | `Nitro` | button | The same input as Start |
| Bill | `Overtake` | button | The bill acceptor's input |
| VolumeUp | `VolumeUp` | button | Volume up |
| VolumeDown | `VolumeDown` | button | Volume down |

Given every 4 ms to the game's `SetControl(code, value)` function. The game runs on its own path without an
I/O board, its "board missing" reboot removed.

**Force feedback**: computed by the game, for the handlebar. No option of its own: the general settings apply.

**Link**: local: up to 8 cabinets, UDP 46364. The machine ID of the game's `prefs` file is read as `CABINET`
gives it, the file left as it is. One cabinet starts the race, the other joins on "JOIN IN NOW!". Raced with
two cabinets. Online: none.

**Lamps and outputs**: none exported.

**Known limits**

- The force feedback is only partly checked: it centres a simulated handlebar in a race, not tried on a real one.
- The menu's Wheel Test says "Force feedback board not found", then plays its forces all the same.
- 49 images a second measured in 1920x1080 on an i5-4590; 60 on another cabinet.

## Other makers

### Crazy Ride (`crazyride`)

UNIS PC, version 1.9.0, year not known, 64 bits, Direct3D 11 (Unreal Engine 4.19),
`CrazyTaxiGame-Win64-Shipping.exe`. It plays alone and linked: a race with two linked cabinets was checked
on real cabinets.

**Native resolution**: 1920x1080, to confirm: the game draws at the screen's size, and its 3D view is whole from this size only.

**Own options** (`[Game.crazyride]`)

| Option | Values (default) | What it does |
|---|---|---|
| `CABINET` | 0 to 8 (`0`) | The cabinet's number in the link; 0: found from the PC's address in `LINK` |
| `VIRTUAL_DISPLAY` | `AUTO`, a size, `OFF` (`AUTO`) | The screen told to the game. `AUTO`: 1920x1080 when the real screen is smaller; under that size the 3D view fills only three quarters of the picture |
| `LINK` | addresses, `AUTO`, `OFF` (empty) | Read from the settings file, not shown in the menu: the cabinets' PCs, cabinet 1 first |

`LINK_NET` and `LINK_WAIT` are read from the file too, for `LINK = AUTO`.

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 1 (left) to 127, middle 64 | Steers, chooses the car |
| Accelerator | `P1_Gas` | pedal, 0 to 255 | Accelerates |
| Brake | `P1_Brake` | pedal, 0 to 255 | Brakes |
| Coin | `P1_Coin` | button | One coin per press |
| Enter | `SelectEnter` | button | Red button: confirms in the test menu |
| MenuDown | `SelectDown` | button | Black button: next line in the test menu |
| Test | `Test` | button | Green button: opens the test menu |
| Start | `P1_Start` | button | Starts a game, then the nitro |
| SeatPause | `SeatStop` | button | "Pause Seat Motion" |

The game reads its serial I/O board and wheel through `Plugins\UsbPluginsDll_R.dll`: windowsloader answers
that DLL's functions itself and opens no port. The wheel's range is the one calibrated in
`Setting_Test_Input.ini`.

**Force feedback**: the game asks for a centring spring and a shake: `FFB_GAIN_SPRING` and `FFB_GAIN_SINE` adjust
them. The seat shaker is not played.

**Link**

- Local link: `LINK` takes up to 8 PCs; checked with two cabinets, in a race of 8 (the computer drives the
  other 6). More than two was never tried.
- Transport: the game's `Plugins\McastUDP.dll`, multicast 234.2.2.1 on UDP 8888, sent by windowsloader to
  each PC of `LINK`. The DLL can also open TCP connections; none was seen in a race.
- Settings: `LINK` and `CABINET` only. When linked, windowsloader gives the game its `bEnableOnline` setting
  as true, which opens its "Searching for other players" screen before the race, and answers its network
  ping.
- To race: start the game on each cabinet, choose a car, and the cabinets meet in the search screen.
- Online: none. The game's connections to outside servers are refused.
- Without `LINK`, the cabinet plays alone with computer drivers.

**Lamps and outputs**: `BoxLight_r`, `_g`, `_b`, `EdgeLight_...`, `SideLight_...`, `MachineSideLight_...` (0
or 1, the order of the colours is supposed), `SpeedLight`, `StopLight`, `BrakeLight` (0 to 3),
`GameStateLight` and `StartLight`. Lit or not: `LampSpeed`, `LampStop`, `LampBrake`, `LampStart`. In its Light
Test: Monitor Inner is `EdgeLight`, Monitor Outer `SideLight`, Marquee `BoxLight`, Cabinet Side
`MachineSideLight`, Brake `BrakeLight`, Start Button `SpeedLight`, which `LampStart` follows; Stop Button should be
`StopLight`. `StartLight` was never seen lit.

**Known limits**

- The force feedback is supposed, and not confirmed against the real board.
- The picture of its attract mode has an open problem.
- The camera is not given to the game ("Camera Error"; Start goes on), so players have no photo.
- Loading takes from 10 s to 2 min 30 s.

### Crazy Speed Arcade (`crazyspeed`)

UNIS PC, 2010, 32 bits, Direct3D 9 (Ogre engine), `release\Client_r.exe` (CRC32 `42B6AC2D`). It plays
offline (Tournament and Time Attack) and linked: both were raced on real cabinets. The code changes for its
dongle, licence and network are made only for that program; another build is left as it is.

**Native resolution**: 1360x768.

**Own options** (`[Game.crazyspeed]`)

| Option | Values (default) | What it does |
|---|---|---|
| `VIRTUAL_DISPLAY` | a size, `AUTO`, `OFF` (`1360x768`) | The screen told to the game, whose 2D screens are drawn for 1360x768 only |
| `FFB_CENTERING` | 0 to 100 % (`50`) | A spring the wheel plays by itself, pulling it to its centre; 0: none. Taken at once |
| `FFB_DAMPER` | 0 to 100 % (`0`) | A damper the wheel plays against its own speed: raise it if the spring swings the wheel. Taken at once |
| `CABINET` | 0 to 8 (`0`) | The cabinet's number in the link; 0: found from the PC's address in `LINK` |
| `LINK` | addresses, `AUTO`, `OFF` (empty) | Read from the settings file, not shown in the menu: the cabinets' PCs, cabinet 1 first |

`LINK_NET` and `LINK_WAIT` are read from the file too, for `LINK = AUTO`.

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 1024 (left) to 0, middle 512 | Steers, chooses in the horizontal menus |
| Accelerator | `P1_Gas` | pedal, 1024 (released) to 0 | Accelerates |
| Brake | `P1_Brake` | pedal, 1024 (released) to 0 | Brakes |
| Coin | `P1_Coin` | button | One coin per press |
| Start | `P1_Start` | button | START/NOS: confirms, and the nitro in a race |
| View | `ViewChange` | button | Changes the camera; renews the game card on the title screen |
| MenuUp | `SelectUp` | button | Vertical menus, up |
| MenuDown | `SelectDown` | button | Vertical menus, down |

Read through UNIS's "game232" board, emulated on COM1 (19200 bauds, frames `AA AA`, 10 bytes,
CRC-16/Modbus). The PC's controllers are hidden from the game's DirectInput. The board's operator button,
which quits the game, is not given.

**Force feedback**: the car's shocks and vibrations, computed by the game, adjusted by `FFB_GAIN_CONSTANT` and
`FFB_GAIN_SINE`. The game has no centring: `FFB_CENTERING` adds it, under
`FFB_GAIN_SPRING`.

**Link**

- Local link: the game's own LAN mode. `LINK` takes up to 8 PCs; raced with two cabinets, more was never
  tried.
- Transport: a broadcast to find the host, then TCP, between the PCs of `LINK` only. The ports are not
  known.
- Settings: `LINK` and `CABINET` only.
- To race: on each cabinet, choose IN-STORE TOURNAMENT in GAME MODE with one short turn of the wheel to the
  right (two turns lead to TIME ATTACK, which has no link). The host chooses the track, and both start
  together.
- Online: none. The connections of the game to its maker's internet server are refused and it shows OFFLINE.

**Lamps and outputs**: none exported; the board's lamp frames are ignored.

**Known limits**

- The camera during the race was reported wrong; not understood yet.
- The shocks' direction was wrong up to 20261216-3; corrected from the game's program, not felt on a wheel since.
- The centring spring brings a real wheel back to its centre; its best strength has still to be set.
- 48 to 58 frames/s in a race on an older PC (Core i5-4590), limited by the game itself; 60 in the menus.
- A white rectangle in the race display comes from a picture missing in the game's data.
- No test menu.

### Storm Rider (`stormrider`)

Wahlap PC, 2013, 32-bit, Direct3D 9, OpenAL, `motobike.exe` (known copy CRC-32 `ED34CEB0`, version 1.2.6), a
motorbike. It plays, alone and linked, checked on real cabinets. The cabinet's HASP key is answered by
windowsloader (`Lock.dll`).

**Native resolution**: 1360x768.

**Own options** (`[Game.stormrider]`):

| Option | Values (default) | What it does |
|---|---|---|
| `CABINET` | 0 to 4 (0) | This cabinet's place in `LINK`; 0: found from the PC's address. |
| `LINK` | addresses, `AUTO` or `OFF` (empty) | Outside the options page: the cabinets' addresses, the same list on each. Empty: alone. |
| `LINK_WAIT`, `LINK_NET` | ms (2500), address prefix (empty) | Outside the options page, for `LINK = AUTO`: the time it listens, the network card to use. |

**Controls**:

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0 to 1023, centre 512 | The handlebar |
| Accelerator | `P1_Gas` | pedal, 0 to 1023 | The throttle |
| Brake | `P1_Brake` | pedal, 0 to 1023 | The game reads an on/off brake: on past half way |
| Coin | `P1_Coin` | button | Coin, the board's slot 0 |
| Test | `Test` | button | Opens the test menu, enters |
| Service | `P1_Service` | button | Service credit |
| Start | `P1_Start` | button | Starts, confirms |
| Boost | `Nitro` | button | The boost switch; no effect seen in a race |
| View1 | `ViewChange` | button | Next choice in the menus, camera in a race, test menu's cursor up |
| View2 | `SelectRight` | button | Test menu's cursor down; nothing seen in the game |
| Up | `SelectUp` | button | Previous choice in the menus, camera in a race |
| Down | `SelectDown` | button | Nothing: no bit of the board is known for it |

Read from Wahlap's board through `motobikeio.dll`, whose functions windowsloader replaces; the board is
never opened. Its memory (coins per credit, free play, bookkeeping, the handlebar's and the throttle's
calibration) is kept in `wl_motobikeio.bin`, in the write folder when there is one, else beside the game. A
memory with no calibration gets the full range at each start: no CONTROL SETTING to do. Without one the
motorbike always turned left in a race and its throttle was never full (up to 20261219-1).

**Force feedback**: none.

**Link**: up to 4 bikes.

- Transport: discovery by UDP broadcast on 9000, sent to each PC of `LINK`; then TCP 5001 and UDP 5002.
- The bikes are told apart by their addresses. The first to start a race serves it, the others join.
- Checked with two cabinets: 1P and 2P on the choice screen, one race of 12 bikes. `LINK = AUTO` is
  accepted; a try in this game is not recorded.

Online: none.

**Lamps and outputs**: none exported. The lights' 16-byte packets are only logged.

**Known limits**:

- The cabinet's lights are not decoded.
- With `[Display] PRESENT = GDI` in agent mode, the race's loading blocked; `DIRECT` did not.

### Wasteland Racers 2071 (`wasteland`)

Trio Tech PC, 2006, 32 bits, Direct3D 8 (played on Direct3D 9 by d3d8to9), `Arcade.exe` (1.6).
It plays. Checked on cabinets: races, the force feedback and a linked race of two.

**Native resolution**: not known: the game draws at the screen's size.

**Own options** (`[Game.wasteland]`)

None. `LINK` and `CABINET` (the cabinet's number) are read from the file only.

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis (0..65534, centre 32767) | Steers, moves in the menus |
| Accelerator | `P1_Gas` | pedal (0..65535) | Accelerator |
| Brake | `P1_Brake` | pedal (0..65535) | Brake |
| Boost | `Nitro` | button | Boost; starts the game (the cabinet has no Start button) |
| Camera | `ViewChange` | button | View |
| Cheat 1 to 4 | `View1` to `View4` | buttons | The four CHEAT buttons |
| Gear | `GearUp` | button | GEAR button |
| Stop | `SeatStop` | button | Stops the moving seat |
| Maintenance, coin | `Test`, `P1_Coin` | buttons | Maintenance menu, coin |

Read through the functions of `SDC2.dll` (a serial board on the cabinet), which windowsloader answers. The
game does not run without a mouse: a still one is given when the PC has none. No keys of its own.

**Force feedback**: the game holds the wheel in a position, played as a spring: `FFB_GAIN_SPRING` adjusts it.

**Link**

- Local: `LINK` takes up to 8 cabinets; the game's own maximum is not established. The cabinets elect a host
  by UDP broadcast 2070 (the lowest address), then race with DirectPlay 8 on UDP 5600; Windows' DirectPlay
  feature must be on. They are told apart by their addresses. Press Boost on one, then on the other while the
  first chooses its track. No start order known to be needed. Raced with two cabinets; not known to have been
  tried again since DirectPlay runs without its NAT helper.
- Online: none.

**Lamps and outputs**: `lamp0` to `lamp15`, those named in the cabinet's `Inputs.xml` with that
name too: `LampBoost`, `LampView1` (CAMERA), `LampCheat1`, `LampActiveBoost`, `LampBrake` on a known cabinet.

**Known limits**

- Holding the Stop button was seen to crash the game.
- The introduction film runs about 90 s before the first menu, and stayed black on one test PC.
- The calibration program the maintenance menu starts is refused.

### Frenzy Express (`frenzyexpress`)

Uniana PC, 2001, 32-bit, OpenGL, 640x480, `xwin.exe` (known copy CRC-32 `DBAF1475`). A handlebar and two
pedals pushed in turn, left and right. It plays: controls, test menu and a game up to the race were checked
in agent mode; it also starts and calibrates on a real cabinet. A real handlebar with its motor was not
checked.

**Native resolution**: 640x480.

**Own options**: None.

**Controls**:

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0 to 255, centre 128 | The handlebar |
| Accelerator | `P1_Gas` | pedal, 0 to 255 | Pushes the two pedals in turn, faster when pressed further |
| Brake | `P1_Brake` | pedal, 0 to 255 | Brakes |
| PedalLeft | `PedalLeft` | button | Left foot push |
| PedalRight | `PedalRight` | button | Right foot push |
| Test | `Test` | button | Opens the test menu |
| Service | `P1_Service` | button | Service; also counts a coin |
| Coin | `P1_Coin` | button | Coin |
| Start | `P1_Start` | button | Starts, confirms |
| Left | `SelectLeft` | button | Choice to the left |
| Right | `SelectRight` | button | Choice to the right |

Read through `xio.dll`: windowsloader replaces its `update` function and fills the variables the game reads,
once a frame. The accelerator is windowsloader's addition; the cabinet only has the two pushes. At power-on
the game calibrates the handlebar with its motor; windowsloader gives it the positions it expects, so it
passes with any wheel.

**Force feedback**: computed by the game, for the handlebar. Its vibration goes to the network outputs only.
No option of its own: the general settings apply.

**Link**: None: no program or library of the game uses the network.

**Lamps and outputs**: `lamp` (pattern 1, 2, 4, 8), `LampStart`, `LampSelect` (0 or 1, also sent as
`start_lamp` and `select_lamp`), `vibration` (3 at
rest), `handlebar_motor` (0, 10 to 23); `RawDrive` gives the force.

**Known limits**:

- A real handlebar, vJoy and the lamps have no recorded check on a cabinet.
- Another build of `xwin.exe` keeps the game's own calibration, which fails on a wheel the motor does not
  turn.

### NASCAR Team Racing, NASCAR Racing (`nascar`)

Global VR PC, 32 bits, Direct3D 9, `NASCAR_GVR.exe`: NASCAR Team Racing 2.0.2 (2009) and NASCAR Racing 1.1
(2007). Marked in progress: the race alone plays, one race for each start, without the cabinet's own menus.
Checked on cabinets: the track list and races starting. The force feedback was only checked by what is sent,
not on a wheel.

**Native resolution**: 1360x768, the race's size in the logs left on Team Racing's disc.

**Own options** (`[Game.nascar]`)

| Option | Values (default) | What it does |
|---|---|---|
| `TRACK` | a folder of `GameData\Tracks` (`daytona`) | The track raced, or the one first selected in the list |
| `CAR` | car number (`20`) | The player's car |
| `PICK_TRACK` | true, false (true) | windowsloader's list of the copy's tracks before the race |
| `PICK_TIMEOUT` | 0 to 300 s (0) | Takes the selected track after this time without a choice; 0: waits |

In the list: the wheel or the shift lever moves, Start chooses. It is not shown when the command line has
`-track`. Keep the disc's folders: the race needs `NASCAR\Shell\bin` and `WINDOWS\system32`. Team Racing has 13 tracks, NASCAR Racing 6; the fantasy tracks are left out, the race refuses them.

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis (-127..127) | Steers |
| Accelerator | `P1_Gas` | pedal (0..255) | Accelerator |
| Brake | `P1_Brake` | pedal (0..255) | Brake |
| Start | `P1_Start` | button | Start |
| View | `ViewChange` | button | View |
| Look back | `LookBack` | button | Looks behind |
| Nos | `Nitro` | button | Nitrous button |
| Music | `MusicUp` | button | Music button |
| E-brake | `Handbrake` | button | Handbrake |
| Operator | `Test` | button | The cabinet's operator button |
| Shift up, shift down | `GearUp`, `GearDown` | buttons | The 4-position lever one gear up or down |
| Gear 1 to 4 | `Gear1` to `Gear4` | buttons | Set that gear |

No coin and no service button. windowsloader takes the place of the message functions of Global VR's
`GvrIO.dll` and gives the controls as its events, 60 times a second. The race starts with an automatic
gearbox. No keys of its own.

**Force feedback**: the game asks for a spring and a vibration, held by the wheel itself.

**Link**

None. Team Racing's network library (`gvrNetComm.dll`) is left as it is; version 1.1 has none.

**Lamps and outputs**: none; the race commands no lamp.

**Known limits**

- The cabinet's menus, its database and its player accounts are not played.
- What happens after the finish has not been checked.
- The game does not cap its frame rate: on a fast PC it goes above 60 frames/s.
- The sides of the offset spring are not confirmed on a wheel.
- Richmond is drawn without its sun shadow, which made it black.
- The motion seat is refused.

### Need for Speed Underground (`nfsu`)

Global VR PC, 2005, 32 bits, Direct3D 9, `UndergroundGVR.exe` (1.1), 800x600, 60 frames/s.
Marked in progress: the race alone plays, without the cabinet's own menus. After the results, "Retry?" offers
another race, in free play: hold the wheel to the left for YES, then Start or the accelerator. With NO, or after
10 seconds, the game closes. It needs Windows' .NET Framework 3.5 feature. Checked on a cabinet: the picture,
the frame rate and the effects sent;
the force feedback was not judged on a wheel.

**Native resolution**: 800x600.

**Own options** (`[Game.nfsu]`)

None. windowsloader starts the race with `-nosql`, without its database. Keep the disc's folders: the race needs
`WINDOWS\system32`.

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis (-128..127) | Steers |
| Accelerator | `P1_Gas` | pedal (0..255) | Accelerator |
| Brake | `P1_Brake` | pedal (0..255) | Brake |
| Start | `P1_Start` | button | Start; resets the car in a race |
| View | `ViewChange` | button | View |
| Look back | `LookBack` | button | Looks behind |
| Nitrous | `Nitro` | button | Nitrous |
| Music | `MusicUp` | button | Music button |
| E-brake | `Handbrake` | button | Handbrake |
| Operator | `Test` | button | The cabinet's operator button |
| Shift up, shift down | `GearUp`, `GearDown` | buttons | The lever one gear up or down |
| Gear 1 to 6 | `Gear1` to `Gear6` | buttons | Set that gear |

No coin and no service button. windowsloader answers the functions of Global VR's `GVRInputRaw.dll`, from
which the game reads one block of controls. No keys of its own.

**Force feedback**: the game asks for a spring and a vibration, held by the wheel itself.

**Link**

None.

**Lamps and outputs**: none; `GVRInputRaw.dll` has no lamp function.

**Known limits**

- The cabinet's menus, its database and its player accounts are not played; the track and the car are the
  race's own defaults.
- The end was checked with the time run out only, not with a race finished.

### Need for Speed Heat Takedown (`nfsheat`)

Adrenaline Amusements PC (made by Sarbakan), 2023, 64 bits, Direct3D 11 (Unity 2021.2, Mono), `Game.exe` (CRC-32
`B27EF839`, version 210212R). It plays alone. On a cabinet, its wheel simulated: whole races, the saves kept from one
start to the next; not played there by hand yet. A copy patched for another loader (BepInEx, a
`winhttp.dll` beside the game) is played with those patches off: nothing to remove.

**Native resolution**: 1920x1080; it follows the screen's.

**Own options**: none.

**Controls**

| Game's control | controls.ini key | Type | What it does |
|---|---|---|---|
| Steering | `P1_Steer` | wheel axis, 0 to 65534, middle 32767 | Steers, chooses in the menus |
| Accelerator | `P1_Gas` | pedal, 0 to 65535 | Accelerates; joins the game after a coin, confirms in the menus |
| Brake | `P1_Brake` | pedal, 0 to 65535 | Brakes |
| Boost | `Nitro` | button | The nitro |
| Coin | `P1_Coin` | button | Coin |
| Test | `Test` | button | Opens the operator's menu |
| Service | `P1_Service` | button | Operator's menu: selects |
| MenuUp | `SelectUp` | button | Operator's menu: previous |
| MenuDown | `SelectDown` | button | Operator's menu: next |

There is no Start button: a coin, then the accelerator. The controls go through the cabinet's steering board,
emulated on COM3.

**Force feedback**: a spring that stiffens with the speed, the shake of drifts and shocks, held by the wheel itself, and a
push from the side when the car is thrown sideways (another car, a wall). The cabinet's board made them from the state of the car; they are remade here
from the same state, with estimated strengths (openarcadeloader's). `FFB_GAIN_SPRING`, `FFB_GAIN_SINE` and
`FFB_GAIN_CONSTANT` adjust them.

**Link**: none yet. The cabinets meet through a server program (Photon Server) which is not in the known copy.

**Lamps and outputs**: `LampBoost` (the nitro button, 0 or 1); `LampSpotlight_r`, `_g`, `_b` (0 to 255) and
`LampSpotlightChaser` (0 or 1); `LampStrip1_r` to `LampStrip16_b`, the mean colour of each LED strip (0 to 255: 1 to 4 on
the first board, 9 and 10 on the second are used); `LampStripPower1` to `LampStripPower4` (0 or 1).

**Known limits**

- The strength and the direction of the forces were not felt on a wheel.
- It asks much of the graphics card: 25 to 55 frames/s in a race in 1920x1080 on a laptop's GeForce RTX 3050, 14 to 48
  on a cabinet's PC (27 to 57 in 1280x720), 60 in the
  menus. A smaller picture is asked with Unity's arguments after the program's name: `-screen-width 1280 -screen-height 720`.
- The players' camera is not given to the game: a drawn face instead of the photo.
- Its connections to outside servers are refused, as for the other games.
