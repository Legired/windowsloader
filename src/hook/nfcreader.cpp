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

// A real NFC card reader of the PC (nfcreader.h). Three kinds of reader, each read by a thread that
// keeps the card now on it:
// - PC/SC (winscard.dll, loaded only when chosen): the reader's state waited for
//   (SCardGetStatusChange), the card's kind from its ATR (PC/SC part 3: after the RID A0 00 00 03 06,
//   the standard byte and the card's name, 00 01 a MIFARE Classic 1K, 00 3B a FeliCa), its UID or
//   IDm by FF CA 00 00 00; a MIFARE Classic's sector 0 opened by FF 82 (the key loaded) and FF 86
//   (authenticate), its blocks read by FF B0;
// - an NXP PN532 on a serial port (HSU: 00 00 FF, the length and its complement, D4 then the
//   command, the sum's complement, 00; each command acknowledged, then answered D5): SAMConfiguration,
//   RFConfiguration (one try per poll), InListPassiveTarget at 106 kbps type A then 212 kbps FeliCa
//   (polling system code FFFF), InDataExchange for a MIFARE's authentication (60/61) and reads (30);
// - a Sega Aime reader on a serial port (the frames alls.cpp emulates: E0, the length, the address,
//   a sequence number, the command, the payload's length and the payload, an 8-bit sum, D0 escaping
//   D0 and E0): reset 62, radio on 40, poll 42, then for a MIFARE select 43, the key 50 (Aime) or 54
//   (Banapass), authenticate 51 / 55 and read 52;
// - an AIC Pico (whowechina/aic_pico, GPL v3, read for its protocol only): a Raspberry Pi Pico with a
//   PN532 or a PN5180, two USB serial ports, its "AIC Pico AIME Port" (interface 5, VID CAFF) taking the
//   Sega reader's frames (it chooses its protocol from the first frame: E0 then a length under 10).
//   Read as the Sega reader, but: its port found by itself (SetupAPI) when CARD_READER_DEVICE is empty;
//   its authentications always answered done (status 0) and a refused key's reads 16 zeros, so a
//   block 0 of zeros is a refused key (a card's block 0 holds its UID, never zeros); and a refused
//   key leaves the card halted, so the card is polled again (42) before the next key.
// The keys of sector 0: the Aime's "WCCFv2" (57 43 43 46 76 32) and the Banapass's
// (60 90 D0 06 32 F5), as segatools and the community's readers know them.

#include <windows.h>
#include <winscard.h>
#include <setupapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nfcreader.h"
#include "hooks.h"
#include "lang.h"
#include "log.h"
#include "settings.h"

static const unsigned char g_aimeKey[6] = {0x57, 0x43, 0x43, 0x46, 0x76, 0x32};
static const unsigned char g_banaKey[6] = {0x60, 0x90, 0xD0, 0x06, 0x32, 0xF5};

static char g_section[64];
static int g_mode = -1;
static char g_device[128];

static SRWLOCK g_lock = SRWLOCK_INIT;
static WlNfcCard g_card;
static int g_present;
static unsigned g_serial;

void wl_nfc_set_section(const char *section)
{
    snprintf(g_section, sizeof g_section, "%s", section ? section : "");
}

int wl_nfc_mode(void)
{
    if (g_mode >= 0)
        return g_mode;
    const char *section = g_section[0] ? g_section : wl_game_option_section();
    char v[32];
    wl_settings_get(section, "CARD_READER", "EMULATED", v, sizeof v);
    wl_settings_get(section, "CARD_READER_DEVICE", "", g_device, sizeof g_device);
    int mode = WL_NFC_EMULATED;
    if (!_stricmp(v, "PCSC"))
        mode = WL_NFC_PCSC;
    else if (!_stricmp(v, "PN532"))
        mode = WL_NFC_PN532;
    else if (!_stricmp(v, "SEGA"))
        mode = WL_NFC_SEGA;
    else if (!_stricmp(v, "PICO") || !_stricmp(v, "AIC_PICO"))
        mode = WL_NFC_PICO;
    if (mode != WL_NFC_EMULATED)
        wl_log("nfc: real card reader [%s] CARD_READER = %s, CARD_READER_DEVICE = \"%s\"", section, v, g_device);
    g_mode = mode;
    return mode;
}

// ------------------------------------------------------------------------------
// The card kept
// ------------------------------------------------------------------------------

static int bcd_valid(const unsigned char *b, int n)
{
    int nonzero = 0;
    for (int i = 0; i < n; i++)
    {
        if ((b[i] >> 4) > 9 || (b[i] & 15) > 9)
            return 0;
        nonzero |= b[i];
    }
    return nonzero != 0;
}

// The access code: block 2's when it is one, else the ID (big-endian) in decimal on 20 digits
static void card_finish(WlNfcCard *c)
{
    if (c->type == WL_NFC_MIFARE && c->blocksRead && bcd_valid(c->blocks[2] + 6, 10))
    {
        memcpy(c->access, c->blocks[2] + 6, 10);
        return;
    }
    unsigned long long v = 0;
    const unsigned char *id = c->type == WL_NFC_FELICA ? c->idm : c->uid;
    int n = c->type == WL_NFC_FELICA ? 8 : (c->uidLength < 8 ? c->uidLength : 8);
    for (int i = 0; i < n; i++)
        v = v << 8 | id[i];
    char digits[24];
    snprintf(digits, sizeof digits, "%020llu", v);
    for (int i = 0; i < 10; i++)
        c->access[i] = (unsigned char)((digits[i * 2] - '0') << 4 | (digits[i * 2 + 1] - '0'));
}

void wl_nfc_access_digits(const WlNfcCard *card, char out[21])
{
    for (int i = 0; i < 10; i++)
    {
        out[i * 2] = (char)('0' + (card->access[i] >> 4) % 10);
        out[i * 2 + 1] = (char)('0' + (card->access[i] & 15) % 10);
    }
    out[20] = 0;
}

void wl_nfc_chip_hex(const WlNfcCard *card, char out[33])
{
    const unsigned char *id = card->type == WL_NFC_FELICA ? card->idm : card->uid;
    int n = card->type == WL_NFC_FELICA ? 8 : card->uidLength;
    for (int i = 0; i < 16; i++)
        snprintf(out + i * 2, 3, "%02X", i < n ? id[i] : 0);
    out[32] = 0;
}

// A card the reader lost is kept 3 s, as the emulated card after Insert: the ACR122U loses a FeliCa
// and finds it again many times a second (its link dropped by its own polling), and amdaemon, which
// polls twice a second then reads, saw it gone each time. The same card found again within them is
// the one kept; another one replaces it
#define CARD_HOLD_MS 3000
static DWORD g_leftAt; // when the reader lost the card kept, 0 while it is on it

// The card held gone for good once its 3 s are past (under the lock)
static void card_expire(void)
{
    if (g_present && g_leftAt && GetTickCount() - g_leftAt >= CARD_HOLD_MS)
    {
        g_present = 0;
        g_leftAt = 0;
        wl_log("nfc: card taken off the reader");
    }
}

// The card now on the reader, NULL for none
static void publish(WlNfcCard *c)
{
    AcquireSRWLockExclusive(&g_lock);
    card_expire();
    if (!c)
    {
        if (g_present && !g_leftAt)
            g_leftAt = GetTickCount() | 1;
    }
    else
    {
        card_finish(c);
        int same = g_present && g_card.type == c->type && g_card.uidLength == c->uidLength && !memcmp(g_card.uid, c->uid, c->uidLength);
        g_leftAt = 0;
        if (!same)
        {
            g_serial++;
            char digits[21], chip[33];
            wl_nfc_access_digits(c, digits);
            wl_nfc_chip_hex(c, chip);
            wl_log("nfc: card on the reader: %s, ID %.*s, access code %s (%s)", c->type == WL_NFC_FELICA ? "FeliCa" : "MIFARE",
                   (c->type == WL_NFC_FELICA ? 8 : c->uidLength) * 2, chip, digits,
                   c->blocksRead ? (c->banapass ? "block 2, Banapass key" : "block 2, Aime key") : "made of the card's ID");
        }
        else if (g_card.blocksRead && !c->blocksRead) // a read that failed this time: the card's blocks kept
        {
            memcpy(c->blocks, g_card.blocks, sizeof c->blocks);
            c->blocksRead = 1;
            c->banapass = g_card.banapass;
            memcpy(c->access, g_card.access, sizeof c->access);
        }
        g_card = *c;
        g_card.serial = g_serial;
        g_present = 1;
    }
    ReleaseSRWLockExclusive(&g_lock);
}

// The card the thread sees again: unchanged when it is the one kept (its blocks not read again)
static int still_there(const unsigned char *uid, int n)
{
    AcquireSRWLockShared(&g_lock);
    int same = g_present && g_card.uidLength == n && !memcmp(g_card.uid, uid, n);
    ReleaseSRWLockShared(&g_lock);
    return same;
}

// ------------------------------------------------------------------------------
// PC/SC
// ------------------------------------------------------------------------------

// Whether text has part in it, the case not minded
static int contains_i(const char *text, const char *part)
{
    size_t n = strlen(part);
    for (; *text; text++)
        if (!_strnicmp(text, part, n))
            return 1;
    return n == 0;
}

// The card's tries are logged in detail for its first read only (g_pcscVerbose): a card the reader
// sees and windowsloader cannot read says why
static int g_pcscVerbose;

// An APDU: 1 when the card answered 90 00, its data's length in *n; *sw the status words (or the
// error's code when the transmission failed)
static int pcsc_apdu_sw(SCARDHANDLE h, DWORD protocol, const BYTE *cmd, DWORD length, BYTE *out, DWORD *n, unsigned *sw)
{
    BYTE buf[264];
    DWORD got = sizeof buf;
    SCARD_IO_REQUEST pci; // SCARD_PCI_T0/T1 are winscard.dll's data, which its delayed load cannot give
    pci.dwProtocol = protocol == SCARD_PROTOCOL_T0 ? SCARD_PROTOCOL_T0 : SCARD_PROTOCOL_T1;
    pci.cbPciLength = sizeof pci;
    LONG r = SCardTransmit(h, &pci, cmd, length, NULL, buf, &got);
    if (sw)
        *sw = r != SCARD_S_SUCCESS ? (unsigned)r : got >= 2 ? (unsigned)(buf[got - 2] << 8 | buf[got - 1]) : 0;
    if (r != SCARD_S_SUCCESS || got < 2 || buf[got - 2] != 0x90 || buf[got - 1] != 0x00)
        return 0;
    if (out && n)
    {
        DWORD k = got - 2 < *n ? got - 2 : *n;
        memcpy(out, buf, k);
        *n = k;
    }
    return 1;
}

static int pcsc_apdu(SCARDHANDLE h, DWORD protocol, const BYTE *cmd, DWORD length, BYTE *out, DWORD *n)
{
    return pcsc_apdu_sw(h, protocol, cmd, length, out, n, NULL);
}

// A MIFARE Classic's sector 0 with one key and one key type (60 A, 61 B)
static int pcsc_mifare_sector0(SCARDHANDLE h, DWORD protocol, const unsigned char *key, BYTE type, WlNfcCard *c)
{
    BYTE load[11] = {0xFF, 0x82, 0x00, 0x00, 0x06};
    memcpy(load + 5, key, 6);
    BYTE auth[10] = {0xFF, 0x86, 0x00, 0x00, 0x05, 0x01, 0x00, 0x02, type, 0x00};
    if (!pcsc_apdu(h, protocol, load, sizeof load, NULL, NULL) || !pcsc_apdu(h, protocol, auth, sizeof auth, NULL, NULL))
        return 0;
    for (int b = 0; b < 3; b++)
    {
        BYTE read[5] = {0xFF, 0xB0, 0x00, (BYTE)b, 0x10};
        DWORD n = 16;
        if (!pcsc_apdu(h, protocol, read, sizeof read, c->blocks[b], &n) || n != 16)
            return 0;
    }
    return 1;
}

// A FeliCa polled through the ACR122U's own PN532 (its pseudo-APDU FF 00 00 00 Lc, the PN532's
// InListPassiveTarget at 212 then 424 kbps, system code FFFF): its answer D5 4B, one target, its
// POL_RES (length, 01, IDm, PMm), then 90 00. Over the card's connection (h, SCardTransmit), or the
// reader's own one (SCARD_SHARE_DIRECT: SCardControl, the CCID escape) when the card refuses one
#define ACR122_ESCAPE SCARD_CTL_CODE(3500)
static int pcsc_felica_direct(SCARDHANDLE h, DWORD protocol, int direct, WlNfcCard *c)
{
    for (int rate = 1; rate <= 2; rate++)
    {
        BYTE cmd[14] = {0xFF, 0x00, 0x00, 0x00, 0x09, 0xD4, 0x4A, 0x01, (BYTE)rate, 0x00, 0xFF, 0xFF, 0x01, 0x00};
        BYTE a[64];
        DWORD got = 0;
        LONG r;
        if (direct)
            r = SCardControl(h, ACR122_ESCAPE, cmd, sizeof cmd, a, sizeof a, &got);
        else
        {
            SCARD_IO_REQUEST pci;
            pci.dwProtocol = protocol == SCARD_PROTOCOL_T0 ? SCARD_PROTOCOL_T0 : SCARD_PROTOCOL_T1;
            pci.cbPciLength = sizeof pci;
            got = sizeof a;
            r = SCardTransmit(h, &pci, cmd, sizeof cmd, NULL, a, &got);
        }
        if (g_pcscVerbose)
        {
            if (r != SCARD_S_SUCCESS)
                wl_log("nfc:   FeliCa poll at %d kbps through the reader's PN532 (%s): error %08lX%s", rate == 1 ? 212 : 424,
                       direct ? "escape" : "card link", (unsigned long)r,
                       direct && (unsigned long)r == 0x80100016UL ? " (Windows' own CCID driver: escape commands off, ACS's driver needed)" : "");
            else
                wl_log_hex(rate == 1 ? "nfc:   FeliCa poll 212 kbps answered" : "nfc:   FeliCa poll 424 kbps answered", a, got);
        }
        // D5 4B nb tg len 01 IDm(8) PMm(8) ... 90 00
        if (r == SCARD_S_SUCCESS && got >= 22 && a[0] == 0xD5 && a[1] == 0x4B && a[2] >= 1 && a[5] == 0x01)
        {
            memset(c, 0, sizeof *c);
            c->type = WL_NFC_FELICA;
            memcpy(c->idm, a + 6, 8);
            memcpy(c->pmm, a + 14, 8);
            memcpy(c->uid, c->idm, 8);
            c->uidLength = 8;
            return 1;
        }
    }
    return 0;
}

// The card just put on the reader: 1 when read
static int pcsc_read(SCARDCONTEXT ctx, const char *reader, DWORD readerState, WlNfcCard *c)
{
    SCARDHANDLE h;
    DWORD protocol = 0;
    memset(c, 0, sizeof *c);
    LONG r = SCardConnectA(ctx, reader, SCARD_SHARE_SHARED, SCARD_PROTOCOL_T0 | SCARD_PROTOCOL_T1, &h, &protocol);
    if (r != SCARD_S_SUCCESS)
    {
        if (g_pcscVerbose)
            wl_log("nfc: a card on the reader (state %08lX), its connection refused: %08lX%s; trying the reader's own FeliCa poll",
                   (unsigned long)readerState, (unsigned long)r,
                   (unsigned long)r == 0x80100066UL ? " (unresponsive card)" : (unsigned long)r == 0x8010000BUL ? " (sharing violation)" : "");
        // A card the reader cannot open itself (a FeliCa the ACR122U leaves mute): its PN532 asked
        DWORD unused = 0;
        if (SCardConnectA(ctx, reader, SCARD_SHARE_DIRECT, 0, &h, &unused) != SCARD_S_SUCCESS)
            return 0;
        int ok = pcsc_felica_direct(h, 0, 1, c);
        SCardDisconnect(h, SCARD_LEAVE_CARD);
        return ok;
    }
    BYTE atr[40];
    char readerName[256];
    DWORD atrLength = sizeof atr, state = 0, nameLength = sizeof readerName;
    if (SCardStatusA(h, readerName, &nameLength, &state, &protocol, atr, &atrLength) != SCARD_S_SUCCESS)
        atrLength = 0;
    if (g_pcscVerbose)
        wl_log_hex("nfc: a card on the reader, its ATR", atr, atrLength);
    // PC/SC part 3: the storage card's standard and name after the RID A0 00 00 03 06
    int standard = -1, name = -1;
    for (DWORD i = 0; i + 7 < atrLength; i++)
        if (atr[i] == 0xA0 && atr[i + 1] == 0x00 && atr[i + 2] == 0x00 && atr[i + 3] == 0x03 && atr[i + 4] == 0x06)
        {
            standard = atr[i + 5];
            name = atr[i + 6] << 8 | atr[i + 7];
            break;
        }
    int felica = standard == 0x11 || name == 0x003B;
    static const BYTE getUid[5] = {0xFF, 0xCA, 0x00, 0x00, 0x00};
    BYTE uid[16];
    DWORD n = sizeof uid;
    unsigned sw = 0;
    if (!pcsc_apdu_sw(h, protocol, getUid, sizeof getUid, uid, &n, &sw) || n == 0 || (felica && n != 8))
    {
        if (g_pcscVerbose)
            wl_log("nfc:   its ID (FF CA 00 00 00): %s %04X, %lu bytes%s", sw > 0xFFFF ? "error" : "status", sw, (unsigned long)n,
                   felica ? " (a FeliCa: its IDm through the reader's PN532)" : "");
        // a FeliCa (or a card whose kind the ATR does not say) asked through the reader's PN532
        int ok = pcsc_felica_direct(h, protocol, 0, c);
        SCardDisconnect(h, SCARD_LEAVE_CARD);
        return ok;
    }
    c->uidLength = n < sizeof c->uid ? (int)n : (int)sizeof c->uid;
    memcpy(c->uid, uid, c->uidLength);
    if (felica || (standard < 0 && n == 8))
    {
        c->type = WL_NFC_FELICA;
        memcpy(c->idm, uid, 8);
        static const BYTE getPmm[5] = {0xFF, 0xCA, 0x01, 0x00, 0x00}; // some readers (Sony's) give the PMm
        BYTE pmm[16];
        DWORD k = sizeof pmm;
        if (pcsc_apdu(h, protocol, getPmm, sizeof getPmm, pmm, &k) && k == 8)
            memcpy(c->pmm, pmm, 8);
    }
    else
    {
        c->type = WL_NFC_MIFARE;
        // A MIFARE Classic (1K, 4K, Mini): sector 0 with the Aime's key, then the Banapass's, each as key B
        // then key A; a card left halted by a refused key is woken by a reset
        if (name == 0x0001 || name == 0x0002 || name == 0x0026 || standard < 0)
        {
            const unsigned char *keys[2] = {g_aimeKey, g_banaKey};
            for (int k = 0; k < 4 && !c->blocksRead; k++)
            {
                if (pcsc_mifare_sector0(h, protocol, keys[k / 2], (BYTE)(k % 2 ? 0x60 : 0x61), c))
                {
                    c->blocksRead = 1;
                    c->banapass = k >= 2;
                }
                else
                    SCardReconnect(h, SCARD_SHARE_SHARED, SCARD_PROTOCOL_T0 | SCARD_PROTOCOL_T1, SCARD_RESET_CARD, &protocol);
            }
            if (!c->blocksRead && g_pcscVerbose)
                wl_log("nfc:   a MIFARE whose sector 0 opens with neither the Aime's nor the Banapass's key: its access code made of its ID");
        }
    }
    SCardDisconnect(h, SCARD_LEAVE_CARD);
    return 1;
}

// The ACR122U, read by windowsloader itself. Its own polling found a FeliCa, lost it at once and
// found it again without end (its beep, its LED and Windows' chime for a card put in, over and over),
// and windowsloader's own FeliCa polls beside it left it reporting a mute card, a badge never read.
// So its automatic polling is turned off (Set PICC Operating Parameter, FF 00 51: bit 7) and its
// PN532 is asked directly, on the reader's own connection (SCARD_SHARE_DIRECT, CCID escape), every
// 250 ms: InListPassiveTarget at 106 kbps type A (a MIFARE: its UID, its sector 0 opened with the
// Aime's or the Banapass's key by InDataExchange 60/61, read by 30), else at 212 then 424 kbps
// FeliCa (its IDm and PMm), then InRelease. A new card gets one short beep. Windows never sees a card
// put in: no chime. The reader's former setting is logged; it is not given back at the program's end
// (winscard called while the DLL unloads could hang the process), and whether the reader keeps it once
// unplugged is not checked.

// A PN532 command (D4, the command, its data) through the reader: the answer from D5 on, its length; -1
// when the reader did not answer (gone)
static int acr122_pn532(SCARDHANDLE h, const BYTE *d, int n, BYTE *out, int room)
{
    BYTE cmd[64] = {0xFF, 0x00, 0x00, 0x00, (BYTE)n}, a[300];
    memcpy(cmd + 5, d, n);
    DWORD got = 0;
    if (SCardControl(h, ACR122_ESCAPE, cmd, 5 + n, a, sizeof a, &got) != SCARD_S_SUCCESS)
        return -1;
    if (got < 2 || a[got - 2] != 0x90 || a[got - 1] != 0x00)
        return 0;
    int k = (int)got - 2 < room ? (int)got - 2 : room;
    memcpy(out, a, k);
    return k >= 2 && out[0] == 0xD5 ? k : 0;
}

// A reader's own command (FF 00 5x ...): 1 when it answered 90 xx, its byte in *value
static int acr122_command(SCARDHANDLE h, BYTE ins, BYTE p2, int *value)
{
    BYTE cmd[5] = {0xFF, 0x00, ins, p2, 0x00}, a[16];
    DWORD got = 0;
    if (SCardControl(h, ACR122_ESCAPE, cmd, sizeof cmd, a, sizeof a, &got) != SCARD_S_SUCCESS || got < 2 || a[0] != 0x90)
        return 0;
    if (value)
        *value = a[1];
    return 1;
}

// A MIFARE Classic's sector 0 (the target listed): one key, one key type (61 B, 60 A)
static int acr122_sector0(SCARDHANDLE h, const WlNfcCard *c, const unsigned char *key, BYTE type, unsigned char blocks[3][16])
{
    BYTE cmd[16] = {0xD4, 0x40, 0x01, type, 0x02}, a[64];
    memcpy(cmd + 5, key, 6);
    memcpy(cmd + 11, c->uid + (c->uidLength == 7 ? 3 : 0), 4);
    int n = acr122_pn532(h, cmd, 15, a, sizeof a);
    if (n < 3 || a[2] != 0x00)
        return 0;
    for (int b = 0; b < 3; b++)
    {
        BYTE read[5] = {0xD4, 0x40, 0x01, 0x30, (BYTE)b};
        n = acr122_pn532(h, read, sizeof read, a, sizeof a);
        if (n < 19 || a[2] != 0x00)
            return 0;
        memcpy(blocks[b], a + 3, 16);
    }
    return 1;
}

// The reader read by windowsloader until it is gone: 0 when it cannot be (another reader, Windows'
// driver refusing the escape), the usual PC/SC reading then
static int acr122_loop(SCARDCONTEXT ctx, const char *reader)
{
    if (!contains_i(reader, "ACR122"))
        return 0;
    SCARDHANDLE h;
    DWORD protocol = 0;
    LONG r = SCardConnectA(ctx, reader, SCARD_SHARE_DIRECT, 0, &h, &protocol);
    if (r != SCARD_S_SUCCESS)
    {
        wl_log("nfc: ACR122U: its own connection refused (%08lX): read as any PC/SC reader", (unsigned long)r);
        return 0;
    }
    int old = -1;
    if (!acr122_command(h, 0x50, 0x00, &old))
    {
        wl_log("nfc: ACR122U: its polling setting cannot be read (escape commands refused): read as any PC/SC reader");
        SCardDisconnect(h, SCARD_LEAVE_CARD);
        return 0;
    }
    int now = old;
    if ((old & 0x80) && !acr122_command(h, 0x51, (BYTE)(old & 0x7F), &now))
    {
        wl_log("nfc: ACR122U: its polling setting cannot be changed: read as any PC/SC reader");
        SCardDisconnect(h, SCARD_LEAVE_CARD);
        return 0;
    }
    // one passive activation try per InListPassiveTarget: with no card it answers at once
    static const BYTE retries[] = {0xD4, 0x32, 0x05, 0xFF, 0x01, 0x01};
    BYTE a[64];
    acr122_pn532(h, retries, sizeof retries, a, sizeof a);
    wl_log("nfc: ACR122U read by windowsloader every 250 ms (its own polling off: setting %02X -> %02X; %02X its former value)", old,
           old & 0x7F, old);
    const unsigned char *keys[2] = {g_aimeKey, g_banaKey};
    for (;;)
    {
        static const BYTE listA[] = {0xD4, 0x4A, 0x01, 0x00};
        static const BYTE listF212[] = {0xD4, 0x4A, 0x01, 0x01, 0x00, 0xFF, 0xFF, 0x01, 0x00};
        static const BYTE listF424[] = {0xD4, 0x4A, 0x01, 0x02, 0x00, 0xFF, 0xFF, 0x01, 0x00};
        static const BYTE release[] = {0xD4, 0x52, 0x00};
        WlNfcCard c;
        memset(&c, 0, sizeof c);
        int found = 0;
        // D5 4B nb tg SENS_RES(2) SEL_RES idLength id
        int n = acr122_pn532(h, listA, sizeof listA, a, sizeof a);
        if (n < 0)
            break;
        if (n >= 8 && a[2] >= 1)
        {
            c.type = WL_NFC_MIFARE;
            c.uidLength = a[7] < 10 ? a[7] : 10;
            memcpy(c.uid, a + 8, c.uidLength);
            if (!still_there(c.uid, c.uidLength) && (a[6] & 0x08)) // a MIFARE Classic just put on: its sector 0
                for (int k = 0; k < 4 && !c.blocksRead; k++)
                {
                    if (k)
                        acr122_pn532(h, listA, sizeof listA, a, sizeof a); // selected again after a refused key
                    if (acr122_sector0(h, &c, keys[k / 2], (BYTE)(k % 2 ? 0x60 : 0x61), c.blocks))
                    {
                        c.blocksRead = 1;
                        c.banapass = k >= 2;
                    }
                }
            found = 1;
        }
        else
            for (int rate = 0; rate < 2 && !found; rate++)
            {
                // D5 4B nb tg length 01 IDm(8) PMm(8)
                n = acr122_pn532(h, rate ? listF424 : listF212, sizeof listF212, a, sizeof a);
                if (n < 0)
                    break;
                if (n >= 22 && a[2] >= 1 && a[5] == 0x01)
                {
                    c.type = WL_NFC_FELICA;
                    memcpy(c.idm, a + 6, 8);
                    memcpy(c.pmm, a + 14, 8);
                    memcpy(c.uid, c.idm, 8);
                    c.uidLength = 8;
                    found = 1;
                }
            }
        if (n < 0)
            break;
        if (found)
        {
            AcquireSRWLockShared(&g_lock);
            unsigned before = g_serial;
            ReleaseSRWLockShared(&g_lock);
            publish(&c);
            AcquireSRWLockShared(&g_lock);
            int fresh = g_serial != before;
            ReleaseSRWLockShared(&g_lock);
            if (fresh) // one short beep (100 ms), the LEDs left as they are
            {
                static const BYTE beep[9] = {0xFF, 0x00, 0x40, 0x00, 0x04, 0x01, 0x00, 0x01, 0x01};
                DWORD got = 0;
                SCardControl(h, ACR122_ESCAPE, beep, sizeof beep, a, sizeof a, &got);
            }
        }
        else
            publish(NULL); // kept 3 s more (publish)
        acr122_pn532(h, release, sizeof release, a, sizeof a);
        Sleep(250);
    }
    SCardDisconnect(h, SCARD_LEAVE_CARD);
    publish(NULL);
    wl_log("nfc: ACR122U gone: looked for again");
    return 1;
}

static DWORD WINAPI pcsc_thread(LPVOID)
{
    SCARDCONTEXT ctx = 0;
    int told = 0;
    for (;;)
    {
        if (!ctx && SCardEstablishContext(SCARD_SCOPE_USER, NULL, NULL, &ctx) != SCARD_S_SUCCESS)
        {
            if (!told++)
                wl_log("nfc: PC/SC unavailable (the Smart Card service): no real card");
            ctx = 0;
            Sleep(3000);
            continue;
        }
        char readers[4096];
        DWORD length = sizeof readers;
        LONG r = SCardListReadersA(ctx, NULL, readers, &length);
        const char *reader = NULL;
        for (const char *p = readers; r == SCARD_S_SUCCESS && *p; p += strlen(p) + 1)
        {
            if (!g_device[0] || contains_i(p, g_device))
            {
                reader = p;
                break;
            }
        }
        if (!reader)
        {
            if (!told++)
                wl_log("nfc: no PC/SC reader%s%s%s found yet (plug one in: it is looked for again)", g_device[0] ? " named \"" : "", g_device,
                       g_device[0] ? "\"" : "");
            if (r == SCARD_E_SERVICE_STOPPED || r == SCARD_E_NO_SERVICE)
            {
                SCardReleaseContext(ctx);
                ctx = 0;
            }
            Sleep(2000);
            continue;
        }
        told = 0;
        char name[256];
        snprintf(name, sizeof name, "%s", reader);
        wl_log("nfc: PC/SC reader \"%s\"", name);
        if (acr122_loop(ctx, name)) // an ACR122U, read by windowsloader until it is gone
        {
            Sleep(1000);
            continue;
        }
        SCARD_READERSTATEA rs;
        memset(&rs, 0, sizeof rs);
        rs.szReader = name;
        rs.dwCurrentState = SCARD_STATE_UNAWARE;
        int read = 0, tries = 0;
        for (;;)
        {
            r = SCardGetStatusChangeA(ctx, read ? 1000 : 300, &rs, 1);
            if (r != SCARD_S_SUCCESS && r != SCARD_E_TIMEOUT)
                break; // the reader gone, the service stopped: looked for again
            if (r == SCARD_S_SUCCESS)
            {
                rs.dwCurrentState = rs.dwEventState & ~SCARD_STATE_CHANGED;
                if (!(rs.dwEventState & SCARD_STATE_PRESENT))
                {
                    if (tries >= 20 && !read)
                        wl_log("nfc: the card taken off the reader, never read (%d tries)", tries);
                    publish(NULL);
                    read = 0;
                    tries = 0;
                }
            }
            if (!(rs.dwCurrentState & SCARD_STATE_PRESENT))
                continue;
            // A card there (a mute one too: a FeliCa the reader cannot open is asked through its PN532),
            // tried again every 300 ms until read; its first try told in detail, then each 20th
            if ((rs.dwCurrentState & SCARD_STATE_PRESENT) && !read)
            {
                WlNfcCard c;
                AcquireSRWLockShared(&g_lock);
                int held = g_present; // the card kept, lost and found again by the reader: its tries quiet
                ReleaseSRWLockShared(&g_lock);
                g_pcscVerbose = tries == 0 && !held;
                if (pcsc_read(ctx, name, rs.dwCurrentState, &c))
                {
                    publish(&c);
                    read = 1;
                }
                else if (++tries % 20 == 0)
                    wl_log("nfc: the card on the reader still unread after %d tries (state %08lX)", tries, (unsigned long)rs.dwCurrentState);
                g_pcscVerbose = 0;
            }
        }
        publish(NULL);
        wl_log("nfc: PC/SC reader \"%s\" lost (%08lX)", name, (unsigned long)r);
        if (r == SCARD_E_SERVICE_STOPPED || r == SCARD_E_NO_SERVICE || r == SCARD_E_INVALID_HANDLE)
        {
            SCardReleaseContext(ctx);
            ctx = 0;
        }
        Sleep(1000);
    }
}

// ------------------------------------------------------------------------------
// Serial readers
// ------------------------------------------------------------------------------

// "COM5" or "COM5:38400"
static HANDLE serial_open(int defaultBaud)
{
    char port[64];
    snprintf(port, sizeof port, "%s", g_device);
    int baud = defaultBaud;
    char *colon = strchr(port, ':');
    if (colon)
    {
        *colon = 0;
        if (atoi(colon + 1) > 0)
            baud = atoi(colon + 1);
    }
    if (!port[0])
        return INVALID_HANDLE_VALUE;
    char path[80];
    snprintf(path, sizeof path, "\\\\.\\%s", port);
    wl_busy_enter(); // the PC's own port, past windowsloader's emulated ones
    HANDLE h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    wl_busy_leave();
    if (h == INVALID_HANDLE_VALUE)
        return h;
    DCB dcb;
    memset(&dcb, 0, sizeof dcb);
    dcb.DCBlength = sizeof dcb;
    GetCommState(h, &dcb);
    dcb.BaudRate = (DWORD)baud;
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fOutxCtsFlow = dcb.fOutxDsrFlow = FALSE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
    dcb.fRtsControl = RTS_CONTROL_ENABLE;
    dcb.fOutX = dcb.fInX = FALSE;
    SetCommState(h, &dcb);
    COMMTIMEOUTS t;
    memset(&t, 0, sizeof t);
    t.ReadIntervalTimeout = MAXDWORD;
    t.ReadTotalTimeoutMultiplier = MAXDWORD;
    t.ReadTotalTimeoutConstant = 20; // a read returns as soon as a byte came, or after 20 ms
    t.WriteTotalTimeoutConstant = 200;
    SetCommTimeouts(h, &t);
    PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);
    wl_log("nfc: serial reader on %s, %d bauds", port, baud);
    return h;
}

static int serial_write(HANDLE h, const unsigned char *b, int n)
{
    DWORD done = 0;
    wl_busy_enter();
    BOOL ok = WriteFile(h, b, (DWORD)n, &done, NULL);
    wl_busy_leave();
    return ok && (int)done == n;
}

// One byte before the deadline (GetTickCount), -1 none, -2 the port lost
static int serial_byte(HANDLE h, DWORD deadline)
{
    for (;;)
    {
        unsigned char b;
        DWORD got = 0;
        wl_busy_enter();
        BOOL ok = ReadFile(h, &b, 1, &got, NULL);
        wl_busy_leave();
        if (!ok)
            return -2;
        if (got)
            return b;
        if ((LONG)(GetTickCount() - deadline) >= 0)
            return -1;
    }
}

// ---- NXP PN532 (HSU) ----

// A command (D4, the command, its data): the answer's data from D5 on, its length; -1 none, -2 the port lost
static int pn532_command(HANDLE h, const unsigned char *d, int n, unsigned char *out, int room, DWORD timeoutMs)
{
    unsigned char f[300];
    f[0] = 0x00, f[1] = 0x00, f[2] = 0xFF, f[3] = (unsigned char)n, f[4] = (unsigned char)(0x100 - n);
    unsigned char sum = 0;
    for (int i = 0; i < n; i++)
    {
        f[5 + i] = d[i];
        sum += d[i];
    }
    f[5 + n] = (unsigned char)(0x100 - sum);
    f[6 + n] = 0x00;
    if (!serial_write(h, f, 7 + n))
        return -2;
    DWORD deadline = GetTickCount() + timeoutMs;
    // the acknowledgement (00 00 FF 00 FF 00), then the answer's frame
    for (int frames = 0; frames < 2; frames++)
    {
        int c, state = 0;
        while (state < 3)
        {
            if ((c = serial_byte(h, deadline)) < 0)
                return c;
            state = (state == 0 && c == 0x00) ? 1 : (state == 1 && c == 0x00) ? 2 : (state == 2 && c == 0xFF) ? 3 : (c == 0x00 ? (state == 2 ? 2 : 1) : 0);
        }
        int len = serial_byte(h, deadline), lcs = serial_byte(h, deadline);
        if (len < 0 || lcs < 0)
            return len < 0 ? len : lcs;
        if (len == 0 && lcs == 0xFF) // the ACK
        {
            serial_byte(h, deadline);
            continue;
        }
        if (((len + lcs) & 0xFF) != 0)
            return -1;
        unsigned char data[256];
        for (int i = 0; i < len; i++)
        {
            if ((c = serial_byte(h, deadline)) < 0)
                return c;
            data[i] = (unsigned char)c;
        }
        serial_byte(h, deadline); // DCS
        serial_byte(h, deadline); // postamble
        if (len < 2 || data[0] != 0xD5)
            return -1;
        int k = len < room ? len : room;
        memcpy(out, data, k);
        return k;
    }
    return -1;
}

static int pn532_start(HANDLE h)
{
    static const unsigned char wake[16] = {0x55, 0x55, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    serial_write(h, wake, sizeof wake);
    unsigned char a[64];
    static const unsigned char sam[] = {0xD4, 0x14, 0x01, 0x14, 0x01};
    if (pn532_command(h, sam, sizeof sam, a, sizeof a, 1000) < 2)
        return 0;
    static const unsigned char version[] = {0xD4, 0x02};
    int n = pn532_command(h, version, sizeof version, a, sizeof a, 500);
    if (n >= 6)
        wl_log("nfc: PN532 firmware %d.%d (IC %02X)", a[3], a[4], a[2]);
    static const unsigned char retries[] = {0xD4, 0x32, 0x05, 0xFF, 0x01, 0x01}; // one passive activation try per poll
    pn532_command(h, retries, sizeof retries, a, sizeof a, 500);
    return 1;
}

// A MIFARE Classic's sector 0 (the target listed): one key, one key type
static int pn532_mifare_sector0(HANDLE h, const WlNfcCard *c, const unsigned char *key, unsigned char type, unsigned char blocks[3][16])
{
    unsigned char cmd[16] = {0xD4, 0x40, 0x01, type, 0x02}, a[64];
    memcpy(cmd + 5, key, 6);
    memcpy(cmd + 11, c->uid + (c->uidLength == 7 ? 3 : 0), 4); // a 7-byte UID: its last 4
    int n = pn532_command(h, cmd, 15, a, sizeof a, 500);
    if (n < 3 || a[2] != 0x00)
        return 0;
    for (int b = 0; b < 3; b++)
    {
        unsigned char read[5] = {0xD4, 0x40, 0x01, 0x30, (unsigned char)b};
        n = pn532_command(h, read, sizeof read, a, sizeof a, 500);
        if (n < 19 || a[2] != 0x00)
            return 0;
        memcpy(blocks[b], a + 3, 16);
    }
    return 1;
}

static void pn532_loop(HANDLE h)
{
    if (!pn532_start(h))
    {
        wl_log("nfc: no PN532 answers on that port");
        return;
    }
    for (;;)
    {
        unsigned char a[64];
        static const unsigned char listA[] = {0xD4, 0x4A, 0x01, 0x00};
        int n = pn532_command(h, listA, sizeof listA, a, sizeof a, 500);
        if (n == -2)
            return;
        if (n >= 8 && a[2] >= 1)
        {
            // D5 4B nb tg SENS_RES(2) SEL_RES idLength id
            WlNfcCard c;
            memset(&c, 0, sizeof c);
            c.type = WL_NFC_MIFARE;
            int idLength = a[7] < 10 ? a[7] : 10;
            c.uidLength = idLength;
            memcpy(c.uid, a + 8, idLength);
            if (!still_there(c.uid, c.uidLength) && (a[6] & 0x08)) // a MIFARE Classic: its sector 0
            {
                const unsigned char *keys[2] = {g_aimeKey, g_banaKey};
                for (int k = 0; k < 4 && !c.blocksRead; k++)
                {
                    if (k)
                        pn532_command(h, listA, sizeof listA, a, sizeof a, 500); // selected again after a refused key
                    if (pn532_mifare_sector0(h, &c, keys[k / 2], (unsigned char)(k % 2 ? 0x60 : 0x61), c.blocks))
                    {
                        c.blocksRead = 1;
                        c.banapass = k >= 2;
                    }
                }
            }
            publish(&c);
        }
        else
        {
            static const unsigned char listF[] = {0xD4, 0x4A, 0x01, 0x01, 0x00, 0xFF, 0xFF, 0x01, 0x00};
            n = pn532_command(h, listF, sizeof listF, a, sizeof a, 500);
            if (n == -2)
                return;
            // D5 4B nb tg length 01 IDm(8) PMm(8)
            if (n >= 22 && a[2] >= 1)
            {
                WlNfcCard c;
                memset(&c, 0, sizeof c);
                c.type = WL_NFC_FELICA;
                memcpy(c.idm, a + 6, 8);
                memcpy(c.pmm, a + 14, 8);
                memcpy(c.uid, c.idm, 8);
                c.uidLength = 8;
                publish(&c);
            }
            else
                publish(NULL);
        }
        static const unsigned char release[] = {0xD4, 0x52, 0x00};
        pn532_command(h, release, sizeof release, a, sizeof a, 200);
        Sleep(200);
    }
}

// ---- Sega's Aime reader ----

static unsigned char g_segaSeq;

static void sega_put(unsigned char *f, int *n, unsigned char b)
{
    if (b == 0xE0 || b == 0xD0)
    {
        f[(*n)++] = 0xD0;
        b--;
    }
    f[(*n)++] = b;
}

// The LEDs: the game's colour (wl_nfc_led) when it gives one, else the loader's own (blue waiting,
// green while a card read is on the reader, red while a card whose blocks could not be read is). The AIC Pico, as a
// Sega reader, keeps its own (red) until it is told one
static volatile LONG g_ledGame; // 0x1000000 | RGB once the game gave a colour

void wl_nfc_led(unsigned char r, unsigned char g, unsigned char b)
{
    InterlockedExchange(&g_ledGame, 0x1000000 | r << 16 | g << 8 | b);
}

// Colour 81 to the LED board (address 8): no answer
static int sega_led(HANDLE h, LONG rgb)
{
    unsigned char raw[8] = {8, 0x08, ++g_segaSeq, 0x81, 3, (unsigned char)(rgb >> 16), (unsigned char)(rgb >> 8),
                            (unsigned char)rgb},
                  f[20];
    int fn = 0;
    unsigned char sum = 0;
    f[fn++] = 0xE0;
    for (int i = 0; i < 8; i++)
    {
        sum += raw[i];
        sega_put(f, &fn, raw[i]);
    }
    sega_put(f, &fn, sum);
    return serial_write(h, f, fn);
}

// A request to the NFC part (address 0): the answer's status, its payload in out (*outLength); -1 none, -2 the port lost
static int sega_request(HANDLE h, unsigned char cmd, const unsigned char *payload, int n, unsigned char *out, int *outLength, DWORD timeoutMs)
{
    unsigned char raw[64] = {(unsigned char)(5 + n), 0x00, ++g_segaSeq, cmd, (unsigned char)n}, f[140];
    memcpy(raw + 5, payload, n);
    int fn = 0;
    unsigned char sum = 0;
    f[fn++] = 0xE0;
    for (int i = 0; i < 5 + n; i++)
    {
        sum += raw[i];
        sega_put(f, &fn, raw[i]);
    }
    sega_put(f, &fn, sum);
    if (!serial_write(h, f, fn))
        return -2;
    DWORD deadline = GetTickCount() + timeoutMs;
    for (;;)
    {
        int c;
        while ((c = serial_byte(h, deadline)) != 0xE0)
            if (c < 0)
                return c;
        unsigned char a[300];
        int an = 0, escape = 0, length = -1;
        for (;;)
        {
            if ((c = serial_byte(h, deadline)) < 0)
                return c;
            if (c == 0xE0) // a new frame
            {
                an = 0, escape = 0, length = -1;
                continue;
            }
            if (c == 0xD0)
            {
                escape = 1;
                continue;
            }
            if (escape)
                c++, escape = 0;
            a[an++] = (unsigned char)c;
            if (an == 1)
                length = c;
            if (length >= 0 && an == length + 1) // the bytes counted, then the sum
                break;
            if (an >= (int)sizeof a)
                return -1;
        }
        // length addr seq cmd status n payload
        if (an < 7 || a[3] != cmd)
            continue; // another command's answer (an LED's)
        int pn = a[5] < an - 7 ? a[5] : an - 7;
        if (out && outLength)
        {
            int k = pn < *outLength ? pn : *outLength;
            memcpy(out, a + 6, k);
            *outLength = k;
        }
        return a[4];
    }
}

// Whether 16 bytes are all zeros
static int all_zeros(const unsigned char *b, int n)
{
    for (int i = 0; i < n; i++)
        if (b[i])
            return 0;
    return 1;
}

static int sega_mifare_sector0(HANDLE h, const WlNfcCard *c, int bana, unsigned char blocks[3][16])
{
    // As amdaemon reads an Aime on a real reader (its own frames, windowsloader-companion.log): its keys
    // given once after the reset (54 the Aime's, 50 the Banapass's), then for each card 43 (select),
    // 55 (or 51) with the UID and 03, the sector's trailer, then 52 for blocks 0, 1 and 2. The AIC Pico
    // is given the key again before each card, as before
    unsigned char p[8], a[32];
    int an = sizeof a, st;
    memcpy(p, c->uid, 4);
    if ((st = sega_request(h, 0x43, p, 4, a, &an, 300)) != 0)
    {
        wl_log("nfc:   MIFARE select (43): %d", st);
        return 0;
    }
    if (g_mode == WL_NFC_PICO)
    {
        an = sizeof a;
        if (sega_request(h, bana ? 0x50 : 0x54, bana ? g_banaKey : g_aimeKey, 6, a, &an, 300) != 0)
            return 0;
    }
    p[4] = 0x03;
    an = sizeof a;
    if ((st = sega_request(h, bana ? 0x51 : 0x55, p, 5, a, &an, 300)) != 0)
    {
        wl_log("nfc:   MIFARE authentication (%02X) with the %s key: %d", bana ? 0x51 : 0x55, bana ? "Banapass" : "Aime", st);
        return 0;
    }
    for (int b = 0; b < 3; b++)
    {
        p[4] = (unsigned char)b;
        an = sizeof a;
        if ((st = sega_request(h, 0x52, p, 5, a, &an, 300)) != 0 || an != 16)
        {
            wl_log("nfc:   MIFARE block %d (52): %d, %d bytes", b, st, an);
            return 0;
        }
        memcpy(blocks[b], a, 16);
        if (b == 0 && all_zeros(blocks[0], 16)) // the key refused (an AIC Pico answers its reads with zeros)
            return 0;
    }
    return 1;
}

static void sega_loop(HANDLE h)
{
    unsigned char a[64];
    int an = sizeof a;
    if (sega_request(h, 0x62, NULL, 0, a, &an, 1000) < 0)
    {
        wl_log("nfc: no Sega reader answers on that port");
        return;
    }
    if (g_mode == WL_NFC_SEGA) // a real reader starts again after its reset: half a second, as YataiDON waits
    {
        Sleep(500);
        an = sizeof a; // the sector 0 keys, once, as amdaemon gives them: 54 the Aime's, 50 the Banapass's
        int aime = sega_request(h, 0x54, g_aimeKey, 6, a, &an, 300);
        an = sizeof a;
        int bana = sega_request(h, 0x50, g_banaKey, 6, a, &an, 300);
        if (aime != 0 || bana != 0)
            wl_log("nfc: Sega reader: keys refused: Aime (54) %d, Banapass (50) %d", aime, bana);
    }
    an = sizeof a;
    if (sega_request(h, 0x32, NULL, 0, a, &an, 500) >= 0)
        wl_log("nfc: %s reader, hardware %.*s", g_mode == WL_NFC_PICO ? "AIC Pico (Sega protocol)" : "Sega", an, (const char *)a);
    LONG ledSent = -1, flash = 0;
    int hadCard = 0, told = 0;
    for (;;)
    {
        static const unsigned char both = 0x03; // MIFARE and FeliCa
        LONG game = g_ledGame, led = game ? game & 0xFFFFFF : hadCard ? flash : 0x0000FF;
        if (led != ledSent)
        {
            if (!sega_led(h, led))
                return;
            ledSent = led;
        }
        an = sizeof a;
        int radio = sega_request(h, 0x40, &both, 1, a, &an, 300);
        if (radio == -2)
            return;
        // A real reader (837-15396, 837-15286) looks for a card once its field is on, and its 42 gives
        // what it found: asked at once, it has found nothing yet. amdaemon waits about 300 ms between
        // the two (its own log: 40, then 42 0.34 s later); an emulated reader or an AIC Pico answers
        // either way
        if (g_mode == WL_NFC_SEGA)
            Sleep(300);
        an = sizeof a;
        int status = sega_request(h, 0x42, NULL, 0, a, &an, 300);
        if (status == -2)
            return;
        if ((radio != 0 || status != 0) && told < 5) // the reader's refusals, the first five, in the log
        {
            told++;
            wl_log("nfc: Sega reader: radio on (40) %d, poll (42) %d (0 is ok, -1 no answer)", radio, status);
        }
        // count, then type (10 MIFARE, 20 FeliCa), the ID's length, the ID
        if (status == 0 && an >= 3 && a[0] >= 1)
        {
            WlNfcCard c;
            memset(&c, 0, sizeof c);
            if (a[1] == 0x20 && a[2] >= 16 && an >= 19)
            {
                c.type = WL_NFC_FELICA;
                memcpy(c.idm, a + 3, 8);
                memcpy(c.pmm, a + 11, 8);
                memcpy(c.uid, c.idm, 8);
                c.uidLength = 8;
            }
            else
            {
                c.type = WL_NFC_MIFARE;
                c.uidLength = a[2] < 10 && a[2] <= an - 3 ? a[2] : 4;
                memcpy(c.uid, a + 3, c.uidLength);
                if (!still_there(c.uid, c.uidLength))
                    for (int bana = 0; bana < 2 && !c.blocksRead; bana++)
                    {
                        if (bana) // the card halted by the refused key: polled again (a real reader as the AIC Pico)
                        {
                            unsigned char again[64];
                            int againLength = sizeof again;
                            if (sega_request(h, 0x42, NULL, 0, again, &againLength, 300) != 0 || againLength < 1 || again[0] < 1)
                                break;
                        }
                        if (sega_mifare_sector0(h, &c, bana, c.blocks))
                        {
                            c.blocksRead = 1;
                            c.banapass = bana;
                        }
                    }
                if (!c.blocksRead)
                    memset(c.blocks, 0, sizeof c.blocks);
            }
            if (!hadCard) // a card just put on: green read, red not read, while it stays on
                flash = c.type == WL_NFC_FELICA || c.blocksRead ? 0x00FF00 : 0xFF0000;
            hadCard = 1;
            publish(&c);
        }
        else
        {
            hadCard = 0;
            publish(NULL);
        }
        an = sizeof a;
        sega_request(h, 0x41, NULL, 0, a, &an, 300);
        Sleep(g_mode == WL_NFC_SEGA ? 100 : 200); // a real reader's round: about half a second, as amdaemon's
    }
}

// ---- AIC Pico ----

// The AIC Pico's AIME port among the PC's serial ports (SetupAPI, the Ports class): a USB device of
// vendor CAFF, its interface 5 (MI_05), its "AIC Pico AIME Port" (the bus's description) when the
// interface number says nothing. Its name (COM7) in port, 1; 0 when no Pico is plugged in
static int pico_find_port(char *port, int room)
{
    static const GUID ports = {0x4D36E978, 0xE325, 0x11CE, {0xBF, 0xC1, 0x08, 0x00, 0x2B, 0xE1, 0x03, 0x18}}; // GUID_DEVCLASS_PORTS
    static const DEVPROPKEY busDesc = {{0x540B947E, 0x8B40, 0x45BC, {0xA8, 0xA2, 0x6A, 0x0B, 0x89, 0x4C, 0xBD, 0xA2}}, 4}; // DEVPKEY_Device_BusReportedDeviceDesc
    HDEVINFO set = SetupDiGetClassDevsA(&ports, NULL, NULL, DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE)
        return 0;
    int found = 0, best = 0;
    SP_DEVINFO_DATA info;
    for (DWORD i = 0; info.cbSize = sizeof info, SetupDiEnumDeviceInfo(set, i, &info); i++)
    {
        char ids[1024] = {0};
        if (!SetupDiGetDeviceRegistryPropertyA(set, &info, SPDRP_HARDWAREID, NULL, (BYTE *)ids, sizeof ids - 2, NULL))
            continue;
        _strupr_s(ids, sizeof ids);
        if (!strstr(ids, "VID_CAFF"))
            continue;
        int score = strstr(ids, "MI_05") ? 1 : 0;
        WCHAR desc[256] = {0};
        DEVPROPTYPE type;
        if (SetupDiGetDevicePropertyW(set, &info, &busDesc, &type, (BYTE *)desc, sizeof desc - sizeof(WCHAR), NULL, 0))
        {
            char d[256];
            WideCharToMultiByte(CP_ACP, 0, desc, -1, d, sizeof d, NULL, NULL);
            if (contains_i(d, "AIME"))
                score = 2;
            else if (contains_i(d, "CLI"))
                continue; // the Pico's command line, never its reader's port
        }
        if (!score || score <= best)
            continue;
        HKEY key = SetupDiOpenDevRegKey(set, &info, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
        if (key == INVALID_HANDLE_VALUE)
            continue;
        char name[64] = {0};
        DWORD size = sizeof name - 1, kind = 0;
        if (RegQueryValueExA(key, "PortName", NULL, &kind, (BYTE *)name, &size) == ERROR_SUCCESS && kind == REG_SZ && !_strnicmp(name, "COM", 3))
        {
            snprintf(port, room, "%s", name);
            found = 1;
            best = score;
        }
        RegCloseKey(key);
    }
    SetupDiDestroyDeviceInfoList(set);
    return found;
}

static DWORD WINAPI serial_thread(LPVOID)
{
    int told = 0;
    int findPico = g_mode == WL_NFC_PICO && !g_device[0]; // the Pico's port found again at each try
    for (;;)
    {
        if (findPico)
        {
            g_device[0] = 0;
            if (!pico_find_port(g_device, sizeof g_device))
            {
                if (!told++)
                    wl_log("nfc: no AIC Pico plugged in (USB VID CAFF, its AIME port); looked for again");
                Sleep(3000);
                continue;
            }
            wl_log("nfc: AIC Pico found, its AIME port %s", g_device);
        }
        HANDLE h = serial_open(115200);
        if (h == INVALID_HANDLE_VALUE)
        {
            if (!told++)
                wl_log("nfc: the reader's port \"%s\" cannot be opened (CARD_READER_DEVICE: COM5...); tried again", g_device);
            Sleep(3000);
            continue;
        }
        told = 0;
        if (g_mode == WL_NFC_PN532)
            pn532_loop(h);
        else
            sega_loop(h);
        publish(NULL);
        CloseHandle(h);
        Sleep(2000);
    }
}

// ------------------------------------------------------------------------------

static BOOL CALLBACK nfc_start(PINIT_ONCE, PVOID, PVOID *)
{
    int mode = wl_nfc_mode();
    if (mode == WL_NFC_EMULATED)
        return TRUE;
    HANDLE t = CreateThread(NULL, 0, mode == WL_NFC_PCSC ? pcsc_thread : serial_thread, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
    return TRUE;
}

int wl_nfc_card(WlNfcCard *card)
{
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    InitOnceExecuteOnce(&once, nfc_start, NULL, NULL);
    if (g_mode == WL_NFC_EMULATED)
        return 0;
    AcquireSRWLockExclusive(&g_lock);
    card_expire();
    int present = g_present;
    if (present && card)
        *card = g_card;
    ReleaseSRWLockExclusive(&g_lock);
    return present;
}
