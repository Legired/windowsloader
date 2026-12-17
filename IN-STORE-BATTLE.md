# Initial D in-store battle (several cabinets on a local network)

*[Français](COMBAT-MAGASIN.md)*

Each cabinet has its own PC, with windowsloader and the game. The cabinets find each other over the
store's local network. The PCs are on the same network, for example 192.168.1.21 for cabinet 1 and
192.168.1.22 for cabinet 2. Their addresses must not change: use a DHCP reservation or a static address.

This applies to Initial D Arcade Stage 6 AA, 7 AAX, 8 Infinity, Zero and THE ARCADE. Initial D 4 and 5
are Lindbergh games, started by linuxloader, not by windowsloader: see its `[Network] ID_SEAT` option.

## Settings

Two options in the game's section of `windowsloader.ini` (or the Tab menu → Game options):

- `LINK`: the real addresses of the cabinets' PCs, cabinet 1 first. **The same line on every PC.**
  Empty or `OFF`: the cabinet plays alone, cut off from the local network, as before.
- `CABINET`: this cabinet's number in `LINK` (1, 2...). `0`: windowsloader works it out from the PC's
  address.

The cabinet's number is its seat. It must match the seat set in the game:

| Game | Section | Seat in the game |
|:--|:--|:--|
| Initial D 6 AA | `[Game.initiald6]` | set by windowsloader: pair A, seat `CABINET` (cabinets 1 and 2) |
| Initial D 7 AAX | `[Game.initiald7]` | set by windowsloader: pair A, seat `CABINET` (cabinets 1 and 2) |
| Initial D 8 Infinity | `[Game.initiald8]` | set by windowsloader: `A1 (LEFT)` for cabinet 1, `A2 (RIGHT)` for cabinet 2 |
| Initial D Zero | `[Game.idz]` | the game's test menu, SEAT NUMBER |
| Initial D THE ARCADE | `[Game.idac]` | the `SEAT` option (left on `S`, the seat is taken from `CABINET`) |

The test menus' seat is kept in the game's save (`wl_sram.bin`, `wl_eeprom.bin`); IDSeatLauncher keeps
one save per seat. The letter is the pair: two cabinets of the same pair share it (`A1` and `A2`); `Z`
plays alone, without looking for a twin. On Initial D 6, 7 and 8, windowsloader writes pair A and seat
`CABINET` into the game's settings (`wl_eeprom.bin`, at 0x1000) once the game has written them itself:
on the first start of a new save, the pair only takes effect on the next start. Without `LINK`, pair A
on seat 1 or 2 goes back to `Z` (alone), even when set by hand. A third cabinet keeps its settings (seat
3 or 4 is another pair, to be set by hand). On Initial D 8, the `SEAT_NUMBER` in `initialD.ini` has no
effect.

The test menu (Test key) restarts the game: windowsloader restarts it itself, with the same options
(`LINK`, `CABINET`, `--write-dir`, `--set`).

## Example: two cabinets

Cabinet 1's PC (192.168.1.21), `windowsloader.ini`:

```ini
[Game.initiald8]
TITLE_SERVER = ARTEMIS
TITLE_HOST = 192.168.1.5
LINK = 192.168.1.21,192.168.1.22
CABINET = 1

[Game.idz]
TITLE_SERVER = ARTEMIS
TITLE_HOST = 192.168.1.5
LINK = 192.168.1.21,192.168.1.22
CABINET = 1

[Game.idac]
LINK = 192.168.1.21,192.168.1.22
CABINET = 1
```

Cabinet 2's PC (192.168.1.22): the same lines, except `CABINET = 2`.

The server (ArcServer) runs on a PC other than the cabinets'. Running it on a cabinet's PC is not
supported yet: its server box and that cabinet's Initial D 6, 7 or 8 both listen on UDP port 51457, and
the other cabinet would take the game's packets sent from that port for the server's.

The same thing from the command line:
`windowsloader.exe --set Game.LINK=192.168.1.21,192.168.1.22 --set Game.CABINET=2 <game>`.

`LINK = AUTO`: the cabinets find each other on the network (UDP 50765) and take the free numbers in the
order they start. The game's seat must still match, so writing the addresses is better. Initial D Zero
refuses `AUTO` (its server box must run on cabinet 1).

## What windowsloader does

### Initial D 6, 7 and 8

- Each cabinet has its own network card, as the game sees it: 192.168.1.(10 + n), MAC
  00:D0:F1:01:02:(08 + n − 1). Cabinet 1 keeps a lone cabinet's (192.168.1.11, MAC …:08).
- The game can talk to the PCs in `LINK`, and only to them on the local network. An address
  192.168.1.(10 + n) is sent to cabinet n's PC; what comes from PC n reaches the game with that address.
- Its broadcasts (the search for the server box and the twin seat, on 192.168.37.255, port
  STORE_SERVER_PORT + 10: 51457 for Initial D 8) go to the server (`TITLE_HOST`, as before) **and** to
  the other PCs in `LINK`, on the same port.
- The pair's packets sent to the server box (pair link, command 4 and its replies) also go to the other
  cabinets in `LINK`, with the sending cabinet's address (at +0x24), as a real server box would relay
  them; ArcServer's does not relay them. Without this: "timeout(pair)" and STORE_NETWORK_NG. The server
  box search (0x0E) and the heartbeat (0x10) stay with it.
- Each cabinet has its own mainboard number (`AAMN-01A0000000n`), written in the eeprom.
- The game takes its own address (the one it puts in its pair packets, and where its twin seat writes
  to it directly) from its card on the store's network (192.168.37.0): it looks for it in 192.168.1.0,
  `LINK`'s network (a fix found by pattern in Initial D 6, 7 and 8). Without this, its address is
  0.0.0.0 and the pair is not recognized ("Connect to the pair cabinet to play!").
- The pair and the seat in the game's settings (see above).
- Its connections to the servers (Initial D 7 and 6 ports redirected to Initial D 8's) do not change.

### Initial D Zero

- As with SWDC: cabinet n = 192.168.172.(10 + n), MAC …:(04 + n − 1), translated to PC n both ways.
- Its broadcasts go to every PC in `LINK` (its own included) instead of staying on the PC.
- The store's server box (`ServerBoxD8_Nu_x64.exe`, started with the game) only stays on cabinet 1: on
  the others it stops right away (log: "the shop's server box is cabinet 1's").
- Each cabinet has its own board serial number (`AAVE-01A9999999n` from cabinet 2 on): with the same
  one, the server box only answers the first cabinet ("Connection cannot confirm").
- Cabinet n's amdaemon sees the same network card as the game (192.168.172.(10 + n)), not cabinet 1's.
- The game takes its own address from its card on the store's network (192.168.158.0): it looks for it
  in 192.168.172.0, `LINK`'s network (a fix for version 2.30). Without this, its address is 0.0.0.0, the
  twin seat does not write to it directly and the store network check fails (ERROR 8402).

### Initial D THE ARCADE

- As with SWDC: cabinet n = 192.168.172.(10 + n), MAC …:(05 + n − 1), broadcasts to every PC in `LINK`.
- `SEAT` left on `S` (alone): the seat written into the DIP switches is `CABINET` (1 to 4, written in
  the file; with `LINK = AUTO` or `CABINET = 0`, set `SEAT` by hand). Seat 1 also serves as the delivery
  server. As always for `SEAT`, amdaemon takes it on the start after the one that created
  `sysfile.dat`.

## The log

At startup, with `LINK`:

```
link: cabinet 2 of 2, its PC 192.168.1.22
link: LINK's PCs are the game's peers, its other sockets as they were (...)
initiald8: shop battle, cabinet 2 of 2 (1=192.168.1.21, 2=192.168.1.22): its card 192.168.1.12, ...
```

Then the first packets exchanged with each cabinet ("link: sent to cabinet 1 ...", "received from")
and their count every 10 s. Without `LINK`: "no LINK: the cabinet plays alone".

## Good to know

- Windows Firewall must let windowsloader and the game through on the private network (UDP and TCP).
- Initial D 6, 7 and 8: the store's server box is ArcServer's (`TITLE_HOST`). It answers the cabinets'
  authentication and heartbeat, not the rest yet: a battle between the two seats of one pair goes
  through their direct link; battles between pairs and tag battles need a more complete server box. A
  cabinet counts the server box as lost, and the pair with it, when it hears nothing from it for 20 s:
  the server box must answer every heartbeat (0x10), otherwise the pair breaks up every 22 s and the
  in-store battle stays closed.
- Tried with two Initial D 8 on one PC (see below): pair A recognized on both sides, ALL.Net and the
  attract screen.
- Tried on two real cabinets (two PCs, ArcServer on a third): Initial D Zero, in-store battle played;
  Initial D 8, pair kept, two-player co-op mode open and in-store battle open; Initial D 6, in-store
  battle found on both sides up to the screen before the race; Initial D 7, pair recognized and kept.
  No race to the finish yet on Initial D 6, 7 and 8.

## Trying it on a single PC

When every address in `LINK` is 127.x, the cabinets are on the same PC: each takes its own (127.0.0.1,
127.0.0.2…) for its servers and sockets, and a relay keeps the game's sockets reaching the servers
(ArcServer). Each cabinet has its own write folder, so its own save and seat. From windowsloader's
folder, once with K = 1 and once with K = 2:

```
windowsloader.exe -c windowsloader.ini --write-dir test\cK --log test\cK.log --set Display.DISPLAY_MODE=WINDOW --set Game.LINK=127.0.0.1,127.0.0.2 --set Game.CABINET=K "<Initial D 8's exe>"
```

Each one's pair and seat take effect on the second start (see above). Keys only go to the window that
has the focus.
