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

// A real NFC card held to a reader of the PC, in place of the emulated one, the same for every game
// that reads cards (Aime: SWDC, Initial D Zero, THE ARCADE, 6, 7 and 8; Banapass: Mario Kart DX,
// Wangan Midnight). Its options in [Game.<name>] and its "Options du jeu" page:
//   CARD_READER         EMULATED (the default): the card of the game's own options (its access
//                       code), put on the reader by Insert / P1_Card, as before
//                       PCSC: a PC/SC reader (ACS ACR122U, Sony RC-S300/RC-S380, any CCID one)
//                       PN532: an NXP PN532 board on a serial port (HSU, 115200 bauds)
//                       SEGA: a Sega Aime reader on a serial port (837-15396, 837-15286, or an
//                       Arduino one speaking its protocol), 115200 bauds
//   CARD_READER_DEVICE  PCSC: a part of the reader's name, empty for the first one; PN532 and SEGA:
//                       the port, COM5 (COM5:38400 for another speed)
// The cards: a MIFARE Classic Aime or Banapass (its access code read from block 2, bytes 6 to 15,
// with the Aime's or the Banapass's key), or a FeliCa (Amusement IC Aime, Banapass, any FeliCa: its
// IDm; its access code the IDm in decimal, as ArcServer and ARTEMiS make it). The reader is read by a
// thread of its own, started on the first question; nothing is read with the emulated card.
// Written for windowsloader from the PC/SC and NXP PN532 specifications and the Sega reader's
// frames as alls.cpp emulates them (segatools' board/sg-nfc.c, public domain).

#pragma once

#include "game.h"

enum
{
    WL_NFC_EMULATED,
    WL_NFC_PCSC,
    WL_NFC_PN532,
    WL_NFC_SEGA
};

enum
{
    WL_NFC_NONE,
    WL_NFC_MIFARE,
    WL_NFC_FELICA
};

struct WlNfcCard
{
    int type;                  // WL_NFC_MIFARE or WL_NFC_FELICA
    unsigned char uid[10];     // MIFARE: its UID (4 or 7 bytes); FeliCa: its IDm
    int uidLength;
    unsigned char idm[8], pmm[8]; // FeliCa
    unsigned char blocks[3][16];  // MIFARE: sector 0's blocks 0 to 2, when its key was known
    int blocksRead;               // 1: blocks read (Aime or Banapass key)
    int banapass;                 // the Banapass key opened it
    unsigned char access[10];     // the access code, BCD (20 digits): block 2's, else made of the ID
    unsigned serial;              // changes each time a card is put on the reader
};

// The options' texts, in nfcreader.cpp (where the catalogues find them)
extern const char g_wlNfcLabel[], g_wlNfcHelp[], g_wlNfcDeviceLabel[], g_wlNfcDeviceHelp[];
extern const WlOptionChoice g_wlNfcChoices[];

#define WL_CARD_READER_OPTIONS                                                                                          \
    {"CARD_READER", g_wlNfcLabel, g_wlNfcHelp, WL_OPTION_CHOICE, g_wlNfcChoices, 0, 0, "EMULATED", 1, NULL, NULL},      \
    {                                                                                                                   \
        "CARD_READER_DEVICE", g_wlNfcDeviceLabel, g_wlNfcDeviceHelp, WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL, NULL      \
    }

// The settings' section the options are read from, for a module whose process is not the game's
// (picodaemon's: "Game.initiald8"); the game's own section otherwise
void wl_nfc_set_section(const char *section);

// WL_NFC_EMULATED, or the real reader chosen (read once)
int wl_nfc_mode(void);

// The card on the real reader now: 1 and *card, 0 none (or the emulated card chosen). The first call
// starts the reader's thread: a card already on it is seen a moment later
int wl_nfc_card(WlNfcCard *card);

// The card's access code as its 20 digits
void wl_nfc_access_digits(const WlNfcCard *card, char out[21]);

// The card's ID as 32 hex digits, its UID or IDm then zeros (a Banapass's "chip ID")
void wl_nfc_chip_hex(const WlNfcCard *card, char out[33]);
