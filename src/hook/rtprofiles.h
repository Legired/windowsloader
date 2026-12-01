// windowsloader - runs Windows arcade games with emulated cabinet hardware
// Copyright (C) 2026 Benjamin Maurin - njz3
// License: GNU General Public License version 3 (GPL v3)
//
// This program is free software: you can redistribute it and/or modify it under the terms of
// the GNU General Public License version 3 as published by the Free Software Foundation.
// It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even
// the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the LICENSE
// file for the full text. The author reserves the right to change the license of this code.

// Batman's players' profiles opened by an Aime card, kept on ArcServer (rtprofiles.cpp)

#pragma once

// Once the settings are read (AIME_ACCESS_CODE, CARD_READER, ARCSERVER of the game's section):
// pinMode tells whether a key opens the game's PIN entry now (1) or the game asks its PIN (2), cardHeld whether P1_Card is held (the emulated
// card), both read by a thread of its own
void wl_rtprofiles_start(const char *game, int (*pinMode)(void), int (*cardHeld)(void));

// The keypad's key the card types now: '0'..'9', '*' or '#', 0 none (read with the board's reports)
char wl_rtprofiles_key(void);
