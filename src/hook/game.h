// windowsloader - runs Windows arcade games with emulated cabinet hardware
// Copyright (C) 2026 Benjamin Maurin - njz3
// License: GNU General Public License version 3 (GPL v3)
//
// This program is free software: you can redistribute it and/or modify it under the terms of
// the GNU General Public License version 3 as published by the Free Software Foundation.
// It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even
// the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the LICENSE
// file for the full text. The author reserves the right to change the license of this code.
//
// Code taken from MAME, linuxloader, sm2-emu, Flycast or segatools stays under the license of
// its own project; such code is marked with its origin.

#pragma once

// Game modules: each one recognizes its game and sets up the hardware it emulates for it.
// Returns 1 when the game is its own.

int wl_game_segarally3(const wchar_t *exePath);
int wl_game_daytona(const wchar_t *exePath, const char **name, const char **title); // both editions
int wl_game_fordracing(const wchar_t *exePath, const char **title); // the game or its GameShell
int wl_game_codemasters(const wchar_t *exePath, const char **name, const char **title); // GRID, DiRT Showdown
int wl_game_ringedge(const wchar_t *exePath, const char **name, const char **title); // Sega RingEdge and RingWide games
int wl_game_taito(const wchar_t *exePath, const char **name, const char **title);    // Taito Type X, X+, X2 (Battle Gear 4...)
int wl_game_konami(const wchar_t *exePath, const char **name, const char **title);   // Konami PC (GTI Club 3)
int wl_game_roadfighters3d(const wchar_t *exePath, const char **name, const char **title); // Konami PC (Road Fighters 3D: jgt.dll in wl_avsboot.exe)
int wl_game_thrilldrive4(const wchar_t *exePath, const char **name, const char **title);   // Konami PC (Thrill Drive 4: td4.exe)
int wl_game_globalvr(const wchar_t *exePath, const char **name, const char **title);       // Global VR (NASCAR's race: NASCAR_GVR.exe; Need for Speed Underground's)
int wl_game_triotech(const wchar_t *exePath, const char **name, const char **title); // Trio Tech PC (Wasteland Racers 2071)
int wl_game_namco(const wchar_t *exePath, const char **name, const char **title);    // Namco System ES3 (Mario Kart Arcade GP DX), ES3X (Wangan Midnight 5 and 6, x64)
int wl_game_adrenaline(const wchar_t *exePath, const char **name, const char **title); // Adrenaline Amusements PC (Need for Speed Heat Takedown, x64)
int wl_game_unis(const wchar_t *exePath, const char **name, const char **title);     // UNIS PC (Crazy Ride, x64; Crazy Speed)
int wl_game_alls(const wchar_t *exePath, const char **name, const char **title);     // Sega ALLS (SWDC, x64: amdaemon and the game)
void wl_allnet_start(unsigned gateway); // allnet.cpp, in amdaemon: ALL.Net and the title server on this PC (gateway 0xC0A8AC01: 192.168.172.1)
void wl_allnet_game(void);              // allnet.cpp, in the game: local ABaaS, or Artemis when TITLE_SERVER=ARTEMIS
void wl_allnet_game_names(void);       // allnet.cpp, in the game: the names it looks up itself (THE ARCADE's echo servers), as amdaemon's
void wl_allnet_game_router(unsigned router); // allnet.cpp, in the game: the shop's router (tenporouter.loc) at this address
void wl_allnet_allow_artemis(void);    // allnet.cpp: Artemis (TITLE_SERVER=ARTEMIS) reachable on the local network
unsigned long wl_allnet_artemis_ip(void); // allnet.cpp: Artemis's address (network order), 0 when TITLE_SERVER is LOCAL
struct sockaddr;
struct sockaddr_in;
int wl_allnet_module_server(const struct sockaddr *a, int len, struct sockaddr_in *to); // allnet.cpp: Initial D 6/7/8's server list address -> TITLE_HOST
int wl_game_stormracer(const wchar_t *exePath, const char **name, const char **title); // Storm Racer G (usb_io.dll)
int wl_game_cardrw(const wchar_t *exePath, const char **name, const char **title);     // Initial D 7 and 8's card unit (picodaemon.exe)
int wl_game_wahlap(const wchar_t *exePath, const char **name, const char **title);     // Storm Rider (motobikeio.dll)
// The running program's CRC-32 (zlib's), read once: how a module tells a build (filecrc.h)
unsigned long wl_game_exe_crc32(void);
int wl_game_rawthrills(const wchar_t *exePath, const char **name, const char **title); // Raw Thrills PC (sdaemon.exe: Fast and Furious...)
int wl_game_uniana(const wchar_t *exePath, const char **name, const char **title);     // Frenzy Express (xio.dll)

// The game recognized by wl_game_init, "unknown" when none: only the observer then runs
const char *wl_game_name(void);
const char *wl_game_title(void); // "Sega Rally 3", for the menu
// A companion (the launcher's, started beside the game: picodaemon, amdaemon): the program of the
// game it goes with (WINDOWSLOADER_COMPANION_OF), NULL for the game itself
const wchar_t *wl_game_companion_of(void);
// The name of the game's folder in the write folder (WRITE_DIR\<it>): the game's short name; a
// companion's module gives its game's, so both write in the same place
const char *wl_game_write_name(void);
void wl_game_set_write_name(const char *name);
// The folder's name from the game's options (read then, before WRITE_DIR's folder is set); NULL:
// the one above
void wl_game_set_write_name_of(const char *(*fn)(void));
void wl_game_init(void);

// A Japanese game's text as on a Japanese Windows: its conversions (MultiByteToWideChar,
// WideCharToMultiByte, LCMapString, the C runtime's locale: crtDll, "msvcr90.dll") in Shift-JIS
// (code page 932) and ja-JP, not in the system's code page
void wl_game_japanese_text(const wchar_t *crtDll);

// The cabinet's boards, for the menu's "Jeu" page, given by the game's module: how the controls
// reach the game ("Controls on JVS board, Sega 837-14572, JVS 3.0 (COM4)") and the wheel's motor
// ("Motor board: Sega-like servoboard (COM1)"); NULL for none
void wl_game_set_boards(const char *controls, const char *motor);
const char *wl_game_controls(void);
const char *wl_game_motor(void);

// A game module's part that needs the settings (its options): given by the module while it
// recognizes its game, called once the settings are read, before the game runs
void wl_game_on_settings(void (*fn)(void));
void wl_game_settings(void);

// KEYCHIP (keychip.cpp): the cabinet's ALL.Net keychip, the one its online server gave it
// ([Game.<short name>] KEYCHIP, else [Network] KEYCHIP). Short: the 11 characters ALL.Net's PowerOn and
// Aime's header carry ("A69E01K0427"); long: the keychip's 16 ("A69E-01K04270000"). NULL when none is
// set, or the game has no server set (offline): the game keeps its own made-up one
const char *wl_keychip_short(void);
const char *wl_keychip_long(void);
void wl_keychip_settings(void); // read with the settings, before the game's module reads its own
void wl_keychip_start(void);    // told to the server, for the games that carry another serial

// A game's own options (gameoptions.h, their tables gameoptions.cpp's); --set Game.KEY=VALUE for
// the game launched. The menu's "Options du jeu" page lists them; "Sauvegarder" and "Sauvegarder
// pour ce jeu" write them with the other settings; the picker too, without starting the game.
#include "gameoptions.h"

// Given by the module while it recognizes its game: a table (copied), or gameoptions.cpp's by its
// name; then the callbacks of one of them that only the module has (its apply, its list)
void wl_game_set_options(const WlGameOption *options, int count);
void wl_game_use_options(const char *table);
void wl_game_option_hooks(const char *key, void (*apply)(const char *value), const WlOptionChoice *(*list)(void));
// A value: --set's, else the file's, else the default
void wl_game_option(const char *key, char *out, size_t size);
int wl_game_option_bool(const char *key);
int wl_game_option_int(const char *key);

// For the menu: the options, the value being edited (first the one read at the start) and the one
// at the start, the section's name, and the edited values written to a file
int wl_game_option_count(void);
const WlGameOption *wl_game_option_at(int i);
char *wl_game_option_edit(int i); // WL_OPTION_VALUE_SIZE bytes
const char *wl_game_option_started(int i);
const char *wl_game_option_section(void); // "Game.bg4"
int wl_game_options_save(const wchar_t *file);
