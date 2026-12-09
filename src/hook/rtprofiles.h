// windowsloader - runs Windows arcade games with emulated cabinet hardware
// Copyright (C) 2026 Benjamin Maurin - njz3
// License: GNU General Public License version 3 (GPL v3)
//
// This program is free software: you can redistribute it and/or modify it under the terms of
// the GNU General Public License version 3 as published by the Free Software Foundation.
// It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even
// the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the LICENSE
// file for the full text. The author reserves the right to change the license of this code.

// The Raw Thrills players' profiles (Batman, Dirty Drivin', The Fast and the Furious, Drift, SuperCars) opened by an Aime card, kept on ArcServer (rtprofiles.cpp);
// also Wacky Races' password (taito.cpp)

#pragma once

// Once the settings are read (AIME_ACCESS_CODE, CARD_READER, ARCSERVER of the game's section):
// pinMode tells whether a key opens the game's PIN entry now (1) or the game asks its PIN (2), cardHeld whether P1_Card is held (the emulated
// card), both read by a thread of its own. pinMode NULL: nothing typed, the game's module reads and writes the card's profile itself
// (wl_rtprofiles_card, wl_rtprofiles_load, wl_rtprofiles_save)
void wl_rtprofiles_start(const char *game, int (*pinMode)(void), int (*cardHeld)(void));

// The profile's files, before wl_rtprofiles_start: <PIN><main> and its backups (NULL none), the
// game's own; Batman's by default (".txt", "_back1.txt", "_back2.txt")
void wl_rtprofiles_files(const wchar_t *main, const wchar_t *backup1, const wchar_t *backup2);

// Or every player's record in one file of the game's folder, before wl_rtprofiles_start: its header's
// size (a magic, then the records used: a dword at +4), records of record bytes, the PIN's text at
// their start, their age (a dword the game raises at each write of another) at +age
void wl_rtprofiles_records(const wchar_t *file, unsigned header, unsigned record, unsigned records, unsigned age);

// The keypad's key the card types now: '0'..'9', '*' or '#', 0 none (read with the board's reports)
char wl_rtprofiles_key(void);

// The card last put on the reader: 1 and its PIN (the profile's name), when it was put (GetTickCount), its profile taken from
// ArcServer before; 0 none yet
int wl_rtprofiles_card(char *pin, size_t size, unsigned long *since);

// The profile of a PIN kept on this PC (its main file): malloc'd, its size in *size; NULL none
unsigned char *wl_rtprofiles_load(const char *pin, unsigned long *size);

// The profile of a PIN written (its files): sent to ArcServer once the game is done with it, as the game's own writes
int wl_rtprofiles_save(const char *pin, const void *data, unsigned long size);
