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

// The IC card reader-writer of Initial D 6, 7 and 8 (RingEdge): a card unit with a printer, a card
// stocker and an RFID reader, on a serial port of picodaemon.exe, the daemon the cabinet's game.bat
// starts beside the game. The game reaches the daemon by shared memory (zmShare00000532); without it,
// error 5101 "no answer from the card reader-writer" after the coin. windowsloader starts picodaemon
// too (launcher.cpp, the companions) and plays the unit here, read in picodaemon.exe:
//   picodaemon -> unit  STX, length (the data's + 6), command, 0, 0, 0, data, ETX, the XOR of the
//                       bytes from the length to ETX (+0x404850); the unit answers ACK
//   picodaemon -> unit  ENQ (+0x404710); the unit answers STX, length, then that many bytes: the
//                       command, its three status bytes (R the card, P the printer, S the unit),
//                       the data, ETX and the XOR
// R (picodaemon +0x40150f): bit 5 the stocker has cards, bits 0-1 a card in the unit, bit 4 a card at
// the slot; after an eject it waits for bits 0-4 to clear, the card taken (+0x404f28). S '0' done,
// '3' busy, '4' nothing came (a card asked for and none put in), '2' an error (+0x401680).
//
// The card (Initial D 8, picodaemon +0x4027c0, +0x403160): an RFID memory of 256 blocks of 8 bytes,
// 2 KB, the player's whole save: page 0 (blocks 0-15) the header, pages 1-15 the data. The RFID
// commands go in the unit's command D1, their first byte the RFID command (+0x401850); the answer's
// data starts with a result code, then that command's bytes, which picodaemon finds at its shared
// memory +0x86. Result codes (+0x401b6c): 0x2B done; 0x3A done "0x89" (a write); 0x8B done with a
// 16-bit block pointer; 0x1A "0x88" no card.
//   4D + 8 bytes         request: the card's type (2 bytes), a word and its 32-bit serial
//   2D + 4 bytes         select one card among several (the anticollision, below)
//   0D + block (16 bits) read 16 blocks (0x80 bytes) from that block
//   ED                   the write pointer back to block 0
//   8D + count (16 bits) the write pointer moved on by count blocks, answered with where it is
//   CD + 8 bytes         write a block at the pointer, which moves on by one
// The card's authentication (+0x402a70) asks the card about 40 values drawn from its serial and two
// keys, and takes the one value the card answers: a cryptographic check of a real card. Here, in
// picodaemon's own process, that step is done by hand (pico_card_auth): the card is emulated.
//
// Where the card lives: on the server, as Initial D Zero's or IDAC's profile. The card is only the
// player's Aime access code ([Game.initiald6], 7's or 8's AIME_ACCESS_CODE): Insert puts that player's
// card in the unit (its 2 KB asked for at ArcServer, GET /id6, /id7 or /id8/card/<code>); a player
// without a card buys one in the game: the stocker's next card is a blank one, the game writes it, and
// the card ejected is sent to ArcServer (PUT) under that access code, as is a card written 3 s ago and
// still in the unit. A copy is kept beside the game (cards\<code>.bin), read when the server has not
// that card or cannot be reached (TITLE_SERVER LOCAL: only that copy).
// No access code set (AIME_ACCESS_CODE empty, the default): no card is ever put in, Insert does
// nothing, the player plays as a guest (or buys a card: a new access code is then made for it and
// written to the settings file, so that nobody else's card is ever loaded or overwritten).
// A card bought while the access code set has a card already (at ArcServer or beside the game: the
// player forgot to put it in before Start) is not saved under that code, which would overwrite the
// player's card with a new one: it is kept beside the game only, as cards\<code>-bought-<date>.bin.

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "game.h"
#include "hooks.h"
#include "log.h"
#include "nfcreader.h"
#include "settings.h"
#include "vdev.h"

#define STX 0x02
#define ETX 0x03
#define ENQ 0x05
#define ACK 0x06

#define CARD_SIZE 2048
#define BLOCK 8
#define BLOCKS (CARD_SIZE / BLOCK)

// R: the stocker has cards, plus where the card is
#define R_STOCKER 0x20
#define R_INSIDE 0x03
#define R_SLOT 0x10

static unsigned char g_in[512], g_out[1024];
static int g_inLength, g_outLength;
static unsigned char g_command; // the last command acknowledged, answered at the next ENQ
static unsigned char g_data[300]; // its data
static int g_dataLength;
static int g_pending;
static CRITICAL_SECTION g_lock;

// The card at the RFID reader: the player's (put in by Insert), or else the stocker's next one, blank
static unsigned char g_card[CARD_SIZE];
static int g_cardPlayer;          // the player's card, not the stocker's
static int g_cardInside;          // the player's card is in the unit (R)
static int g_stockerOut;          // the stocker's card is in the unit, being bought (until its eject)
static int g_cardDirty;           // written since it was last saved
static DWORD g_lastWrite;         // when the game last wrote a block
static char g_cardCode[24];       // the access code the card belongs to
static unsigned g_pointer;        // the write pointer, in blocks
static DWORD g_ejected;           // when the last eject was asked, 0 when none
static volatile LONG g_insertHeld;
// The RFID serial of the card at the reader, fixed when the card comes to it. picodaemon selects
// the card by this serial: a serial that changes under it (a card bought, then saved under the
// player's new number) is another card to it, and the game waits for its own one forever.
static unsigned g_serial;
// Which card bought this is (one more at each eject): whose it is, decided at its first save (save_thread)
static volatile LONG g_buyId;

// A card's serial, made of its access code ("": the stocker's blank card)
static unsigned card_serial(const char *code)
{
    unsigned serial = 0x49443800;
    for (int i = 0; code[i]; i++)
        serial = serial * 31 + (unsigned char)code[i];
    return serial;
}

static const char *SECTION = "Game.initiald8";
static const char *ROUTE = "id8"; // ArcServer's /id8/card, /id7/card or /id6/card: each game has its own save

// ------------------------------------------------------------------------------
// The blank card the stocker hands over: the header picodaemon takes for a card to issue (+0x4027c0
// compares the 8 bytes at 0x10 with "BYY " and "BML "; with the AA 55 marker, the four F0FF words
// and "InitialD" it keeps it as a dispensed card, result 4), the rest of its memory erased
// ------------------------------------------------------------------------------
static void blank_card(void)
{
    memset(g_card, 0xff, sizeof g_card);
    memset(g_card, 0, 0x40);
    memcpy(g_card + 0x10, "BML ", 4);
    for (int i = 0x30; i < 0x38; i += 2)
    {
        g_card[i] = 0xff;
        g_card[i + 1] = 0xf0;
    }
    memcpy(g_card + 0x40, "InitialD", 8);
    g_card[0x48] = 0xaa;
    g_card[0x49] = 0x55;
    g_cardPlayer = 0;
    g_cardDirty = 0;
    g_pointer = 0;
    g_serial = card_serial("");
}

// ------------------------------------------------------------------------------
// The player's access code and ArcServer
// ------------------------------------------------------------------------------
// The real reader's card's access code, when CARD_READER chose one (nfcreader.h): the card put on it
static char g_realCode[24];
// The access code made for a card bought with none set (new_code), until the settings file has it
static char g_newCode[24];

// The player's access code, 20 digits; "" when none is set: a guest, no card of anybody's put in
static void access_code(char *out, size_t size)
{
    char raw[64];
    if (g_realCode[0])
        snprintf(raw, sizeof raw, "%s", g_realCode);
    else if (g_newCode[0])
        snprintf(raw, sizeof raw, "%s", g_newCode);
    else
    {
        wl_settings_get(SECTION, "AIME_ACCESS_CODE", "", raw, sizeof raw);
    }
    size_t n = 0;
    for (const char *p = raw; *p && n + 1 < size && n < 20; p++)
        if (*p >= '0' && *p <= '9')
            out[n++] = *p;
    if (n == 0)
    {
        if (size)
            out[0] = 0;
        return;
    }
    while (n < 20 && n + 1 < size)
        out[n++] = '0';
    out[n] = 0;
}

// A card bought with no access code set: a new one for this player (5370 and 16 random digits),
// written to the settings file so that Insert puts that card back in at the next game
static void new_code(char *out, size_t size)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    unsigned long long x = (unsigned long long)t.QuadPart ^ ((unsigned long long)GetTickCount() << 32) ^ GetCurrentProcessId();
    char code[24] = "5370";
    for (int i = 4; i < 20; i++)
    {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        code[i] = (char)('0' + x % 10);
    }
    code[20] = 0;
    snprintf(g_newCode, sizeof g_newCode, "%s", code);
    snprintf(out, size, "%s", code);
    int saved = wl_settings_write(wl_settings_file(), SECTION, "AIME_ACCESS_CODE", code);
    wl_log("card unit: no card number set: the card bought is kept under a new one, %s%s", code,
           saved ? " (written to the settings file, AIME_ACCESS_CODE)" : " (the settings file could not be written: note it down)");
}

static int server_on(void)
{
    char v[32];
    wl_settings_get(SECTION, "TITLE_SERVER", "ARTEMIS", v, sizeof v);
    if (!_stricmp(v, "LOCAL"))
        return 0;
    // No server built in: each player names their own (TITLE_HOST); none, the cards stay beside the game
    char host[128];
    wl_settings_get(SECTION, "TITLE_HOST", "", host, sizeof host);
    if (!host[0])
    {
        static volatile LONG warned;
        if (!InterlockedExchange(&warned, 1))
            wl_log("card unit: TITLE_HOST is empty: no ArcServer set, the cards are kept beside the game. "
                   "Set your server's address in the game's options (TITLE_HOST)");
        return 0;
    }
    return 1;
}

// One HTTP/1.0 request to ArcServer (TITLE_HOST:TITLE_PORT, the game's own server): the status, the
// body in out (its length in *outLength); -1 when the server cannot be reached. Out of windowsloader's
// own network rules (wl_busy): picodaemon itself never goes out.
static int http(const char *method, const char *path, const unsigned char *body, int bodyLength, unsigned char *out, int outSize,
                int *outLength)
{
    char host[128], port[16];
    wl_settings_get(SECTION, "TITLE_HOST", "", host, sizeof host);
    wl_settings_get(SECTION, "TITLE_PORT", "8088", port, sizeof port);
    if (outLength)
        *outLength = 0;
    wl_busy_enter();
    int status = -1;
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    struct addrinfo hints = {0}, *ai = NULL;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (!getaddrinfo(host, port, &hints, &ai) && ai)
    {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        DWORD timeout = 5000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout, sizeof timeout);
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&timeout, sizeof timeout);
        if (s != INVALID_SOCKET && !connect(s, ai->ai_addr, (int)ai->ai_addrlen))
        {
            char head[512];
            int n = snprintf(head, sizeof head,
                             "%s %s HTTP/1.0\r\nHost: %s\r\nContent-Type: application/octet-stream\r\nContent-Length: %d\r\nConnection: close\r\n\r\n",
                             method, path, host, bodyLength);
            int ok = send(s, head, n, 0) == n;
            if (ok && bodyLength > 0)
                ok = send(s, (const char *)body, bodyLength, 0) == bodyLength;
            char reply[CARD_SIZE + 2048]; // not shared: a card may be sent while another one is asked
            int got = 0, r;
            while (ok && got < (int)sizeof reply && (r = recv(s, reply + got, (int)sizeof reply - got, 0)) > 0)
                got += r;
            int code;
            if (got > 12 && sscanf_s(reply, "HTTP/%*d.%*d %d", &code) == 1)
            {
                status = code;
                const char *end = NULL;
                for (int i = 0; i + 3 < got; i++)
                    if (!memcmp(reply + i, "\r\n\r\n", 4))
                    {
                        end = reply + i + 4;
                        break;
                    }
                if (end && out && outLength)
                {
                    int length = got - (int)(end - reply);
                    if (length > outSize)
                        length = outSize;
                    memcpy(out, end, length);
                    *outLength = length;
                }
            }
        }
        if (s != INVALID_SOCKET)
            closesocket(s);
        freeaddrinfo(ai);
    }
    wl_busy_leave();
    return status;
}

static void local_path(const char *code, char *out, size_t size)
{
    char dir[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, dir, sizeof dir);
    while (n && dir[n - 1] != '\\')
        n--;
    dir[n] = 0;
    char cards[MAX_PATH];
    snprintf(cards, sizeof cards, "%scards", dir);
    CreateDirectoryA(cards, NULL);
    snprintf(out, size, "%s\\%s.bin", cards, code);
}

static int local_read(const char *code, unsigned char *card)
{
    char path[MAX_PATH];
    local_path(code, path, sizeof path);
    FILE *f = NULL;
    if (fopen_s(&f, path, "rb") || !f)
        return 0;
    int n = (int)fread(card, 1, CARD_SIZE, f);
    fclose(f);
    return n == CARD_SIZE;
}

static int local_write(const char *code, const unsigned char *card)
{
    char path[MAX_PATH];
    local_path(code, path, sizeof path);
    FILE *f = NULL;
    if (fopen_s(&f, path, "wb") || !f)
        return 0;
    int n = (int)fwrite(card, 1, CARD_SIZE, f);
    return fclose(f) == 0 && n == CARD_SIZE;
}

// What the server had last, as far as this PC knows: its sum, beside the card (<code>.srv). A card
// saved while the server was away is the newer one when the server still has what it had then; when it
// has changed since, the card was played elsewhere and the server's is right
static unsigned long long card_sum(const unsigned char *card)
{
    unsigned long long h = 1469598103934665603ULL;
    for (int i = 0; i < CARD_SIZE; i++)
        h = (h ^ card[i]) * 1099511628211ULL;
    return h;
}

static void beside_path(const char *code, const char *suffix, char *out, size_t size)
{
    local_path(code, out, size);
    char *dot = strrchr(out, '.');
    if (dot)
        *dot = 0;
    strcat_s(out, size, suffix);
}

static int server_sum(const char *code, unsigned long long *sum)
{
    char path[MAX_PATH];
    beside_path(code, ".srv", path, sizeof path);
    FILE *f = NULL;
    if (fopen_s(&f, path, "r") || !f)
        return 0;
    int n = fscanf_s(f, "%llx", sum);
    fclose(f);
    return n == 1;
}

static void server_has(const char *code, const unsigned char *card)
{
    char path[MAX_PATH];
    beside_path(code, ".srv", path, sizeof path);
    FILE *f = NULL;
    if (fopen_s(&f, path, "w") || !f)
        return;
    fprintf(f, "%016llx\n", card_sum(card));
    fclose(f);
}

static int card_send(const char *code, const unsigned char *card)
{
    char path[64];
    snprintf(path, sizeof path, "/%s/card/%s", ROUTE, code);
    int status = http("PUT", path, card, CARD_SIZE, NULL, 0, NULL);
    if (status == 200)
        server_has(code, card);
    wl_log("card unit: card %s sent to ArcServer -> %d%s", code, status, status == 200 ? "" : " (kept beside the game only)");
    return status == 200;
}

// The card ejected, written since it came in: kept on the server and beside the game
struct CardSave
{
    char code[64];
    unsigned char card[CARD_SIZE];
    LONG seq;
    int bought;     // the stocker's card being bought (g_buyId at the time), not a card put in
    LONG buyId;
    int fresh;      // bought: its code was made for it (new_code), no card to protect under it
    char file[64];  // bought: the file save_card wrote at once, the code's own when it is known to be
    int written;    // free, else the aside one
};

// The saves one at a time, a newer one never overwritten by an older one finishing late
static CRITICAL_SECTION g_saveLock;
static volatile LONG g_saveSeq, g_savedSeq;

// Whether an access code has a card already: 1 beside the game, 2 at ArcServer, 3 ArcServer did not say
// (no answer, an error); 0 only when there is no copy beside the game and ArcServer answers 404 (or no
// server is set)
static int code_has_card(const char *code, int *status)
{
    *status = 0;
    unsigned char *card = (unsigned char *)malloc(CARD_SIZE);
    int has = local_read(code, card) ? 1 : 0;
    if (!has && server_on())
    {
        char path[64];
        int length = 0;
        snprintf(path, sizeof path, "/%s/card/%s", ROUTE, code);
        *status = http("GET", path, NULL, 0, card, CARD_SIZE, &length);
        if (*status == 200 && length == CARD_SIZE)
            has = 2;
        else if (*status != 404)
            has = 3;
    }
    free(card);
    return has;
}

// A card bought is kept under its player's access code only when that code has no card yet: asked at
// its first save, for the code it is saved under then (a real reader's card, AIME_ACCESS_CODE changed in
// the game, a card made earlier in this run). Not asked for a code just made for it (new_code): nobody
// has that one. Otherwise it is kept aside, beside the game only, never over the player's card. ArcServer may be
// long to answer and the game closed meanwhile (picodaemon with it): the card is on the disk before it
// is asked, under the aside name (save_card), its file dropped once the card has its own.
// Called with g_saveLock held.
static LONG g_decidedBuy = -1;
static int g_decidedAside;

static int bought_aside(const CardSave *s)
{
    if (s->buyId == g_decidedBuy)
        return g_decidedAside;
    g_decidedBuy = s->buyId;
    int status = 0;
    int has = s->fresh ? 0 : code_has_card(s->code, &status);
    g_decidedAside = has != 0;
    if (has)
    {
        char why[64];
        if (has == 1)
            snprintf(why, sizeof why, "a copy is beside the game");
        else if (has == 2)
            snprintf(why, sizeof why, "ArcServer has it");
        else
            snprintf(why, sizeof why, "ArcServer did not say whether it has one: %d", status);
        wl_log("card unit: a card bought for card %s, which exists already or may (%s): not saved under that "
               "number, which would overwrite it; kept beside the game as cards\\%s.bin. To start a new card for "
               "real, empty AIME_ACCESS_CODE",
               s->code, why, s->file);
    }
    else if (!s->fresh)
        wl_log("card unit: card %s has no card yet: the card bought is kept under that number", s->code);
    return g_decidedAside;
}

// The card being bought, written to the disk by save_card (g_lock held): its aside file's name, its last
// save and its last one to that file. Once its code is known to be free, its saves go to its own file
static LONG g_asideBuy = -1, g_asideSeq, g_lastSeq;
static char g_asideName[64];
// The last card bought whose code was made for it (new_code), and the last one kept under its code
static LONG g_freshBuy = -1, g_keptBuy = -1;

// The card bought gets its code: its own file written (unless save_card did, this save or a newer one),
// the aside one dropped (unless a newer save wrote it since: that save's thread drops it)
static void bought_keep(const CardSave *s)
{
    EnterCriticalSection(&g_lock);
    int direct = !strcmp(s->file, s->code), ok = 1;
    int newer = g_asideBuy == s->buyId && g_lastSeq != s->seq;
    if (!(direct && s->written) && !(newer && g_keptBuy == s->buyId))
        ok = local_write(s->code, s->card);
    if (ok)
    {
        g_keptBuy = s->buyId;
        if (!direct && s->written && (g_asideBuy != s->buyId || g_asideSeq == s->seq))
        {
            char path[MAX_PATH];
            local_path(s->file, path, sizeof path);
            DeleteFileA(path);
        }
    }
    else
        wl_log("card unit: cards\\%s.bin could not be written%s", s->code, s->written && !direct ? ": the card stays in its aside file too" : "");
    LeaveCriticalSection(&g_lock);
}

static DWORD WINAPI save_thread(LPVOID p)
{
    CardSave *s = (CardSave *)p;
    EnterCriticalSection(&g_saveLock);
    if (s->seq < g_savedSeq)
    {
        LeaveCriticalSection(&g_saveLock);
        free(s);
        return 0;
    }
    g_savedSeq = s->seq;
    int aside = s->bought && bought_aside(s);
    if (aside)
    {
        // Written by save_card, perhaps by a newer save since: again only when it could not be
        if (!s->written)
            s->written = local_write(s->file, s->card);
        if (s->written)
            wl_log("card unit: card bought kept beside the game only, as cards\\%s.bin (not sent to ArcServer)", s->file);
        else
            wl_log("card unit: card bought: cards\\%s.bin could not be written: the card is lost", s->file);
    }
    else if (s->bought)
        bought_keep(s);
    else
        local_write(s->code, s->card);
    if (!aside && server_on())
        card_send(s->code, s->card);
    else if (!aside)
        wl_log("card unit: card %s kept beside the game (no server: TITLE_SERVER LOCAL or TITLE_HOST empty)", s->code);
    LeaveCriticalSection(&g_saveLock);
    free(s);
    return 0;
}

// The card in the unit as it is now, saved under its owner's access code (the player's card) or the
// player's (the stocker's card being written: a card just bought). Called with g_lock held.
static void save_card(const char *why)
{
    CardSave *s = (CardSave *)calloc(1, sizeof *s);
    if (!g_cardPlayer && !g_cardCode[0])
    {
        // The card being bought, saved the first time: the player's code then, until its eject (whether
        // it is kept under it is decided by its first save, bought_aside)
        char code[24];
        access_code(code, sizeof code);
        if (!code[0])
        {
            new_code(code, sizeof code);
            g_freshBuy = g_buyId;
        }
        snprintf(g_cardCode, sizeof g_cardCode, "%s", code);
    }
    s->bought = !g_cardPlayer;
    s->buyId = g_buyId;
    snprintf(s->code, sizeof s->code, "%s", g_cardCode);
    memcpy(s->card, g_card, CARD_SIZE);
    s->seq = InterlockedIncrement(&g_saveSeq);
    g_cardDirty = 0;
    if (s->bought)
    {
        s->fresh = g_freshBuy == s->buyId;
        if (g_asideBuy != s->buyId)
        {
            SYSTEMTIME t;
            GetLocalTime(&t);
            snprintf(g_asideName, sizeof g_asideName, "%s-bought-%04d%02d%02d-%02d%02d%02d", s->code, t.wYear, t.wMonth,
                     t.wDay, t.wHour, t.wMinute, t.wSecond);
            g_asideBuy = s->buyId;
        }
        g_lastSeq = s->seq;
        if (s->fresh || g_keptBuy == s->buyId)
            snprintf(s->file, sizeof s->file, "%s", s->code);
        else
        {
            snprintf(s->file, sizeof s->file, "%s", g_asideName);
            g_asideSeq = s->seq;
        }
        s->written = local_write(s->file, s->card);
    }
    wl_log("card unit: card %s saved (%s)", s->code, why);
    CloseHandle(CreateThread(NULL, 0, save_thread, s, 0, NULL));
}

// The card saved while it is still in the unit too, 3 s after the game's last write: a game closed
// or crashed before the eject keeps its race
static DWORD WINAPI autosave_thread(LPVOID)
{
    for (;;)
    {
        Sleep(500);
        EnterCriticalSection(&g_lock);
        if (g_cardDirty && GetTickCount() - g_lastWrite > 3000)
            save_card("written, still in the unit");
        LeaveCriticalSection(&g_lock);
    }
}

// Insert: the player's card into the unit, its 2 KB from the server (or the copy beside the game)
static DWORD WINAPI insert_thread(LPVOID)
{
    char code[24];
    access_code(code, sizeof code);
    if (!code[0])
    {
        wl_log("card unit: Insert: no card number set (AIME_ACCESS_CODE empty): no card put in, the player plays as a guest");
        InterlockedExchange(&g_insertHeld, 0);
        return 0;
    }
    unsigned char *card = (unsigned char *)malloc(CARD_SIZE);
    static unsigned char kept[CARD_SIZE]; // the copy beside the game (one insertion at a time: g_insertHeld)
    int found = 0;
    EnterCriticalSection(&g_saveLock); // a save under way first: the server's card before it is an old one
    if (server_on())
    {
        char path[64];
        int length = 0;
        snprintf(path, sizeof path, "/%s/card/%s", ROUTE, code);
        int status = http("GET", path, NULL, 0, card, CARD_SIZE, &length);
        wl_log("card unit: card %s asked at ArcServer -> %d (%d bytes)", code, status, length);
        if (status == 200 && length == CARD_SIZE)
        {
            found = 1;
            unsigned long long had = 0;
            int known = server_sum(code, &had);
            int newer = 0;
            // Without a sum known, which of two different cards is the newer cannot be told: the server's,
            // the other kept
            if (local_read(code, kept) && card_sum(kept) != card_sum(card) && (!known || card_sum(kept) != had))
            {
                newer = known && card_sum(card) == had;
                if (newer)
                {
                    wl_log("card unit: card %s: the copy beside the game is newer (the server was away when it was saved): taken", code);
                    memcpy(card, kept, CARD_SIZE);
                    card_send(code, card);
                }
                else
                {
                    char old[MAX_PATH];
                    beside_path(code, ".old.bin", old, sizeof old);
                    FILE *f = NULL;
                    if (!fopen_s(&f, old, "wb") && f)
                    {
                        fwrite(kept, 1, CARD_SIZE, f);
                        fclose(f);
                    }
                    wl_log("card unit: card %s: another one at the server: it is taken, the copy beside the game kept as %s", code, old);
                }
            }
            local_write(code, card);
            if (!newer && (!known || card_sum(card) != had)) // the newer one: known there once sent (card_send)
                server_has(code, card);
        }
        else if ((found = local_read(code, card)) != 0)
            wl_log("card unit: card %s taken from the copy beside the game", code);
    }
    else
        found = local_read(code, card);
    LeaveCriticalSection(&g_saveLock);
    EnterCriticalSection(&g_lock);
    if (found && (g_cardInside || g_stockerOut))
        // A card is in the unit already (the player's, or the stocker's being bought): it stays, the
        // game may be writing it
        wl_log("card unit: card %s left out: a card is in the unit already%s", code, g_stockerOut ? " (being bought)" : "");
    else if (found)
    {
        memcpy(g_card, card, CARD_SIZE);
        snprintf(g_cardCode, sizeof g_cardCode, "%s", code);
        g_serial = card_serial(code);
        g_cardPlayer = 1;
        g_cardInside = 1;
        g_cardDirty = 0;
        g_pointer = 0;
        g_ejected = 0;
        wl_log("card unit: card %s put in", code);
    }
    else
        wl_log("card unit: %s has no Initial D 8 card yet: buy one in the game (it will be kept under that number)", code);
    LeaveCriticalSection(&g_lock);
    free(card);
    InterlockedExchange(&g_insertHeld, 0);
    return 0;
}

// P1_Card (controls.ini, Insert by default) as the game's process reads it (ringedge.cpp's
// id_card_publish): picodaemon has no controls of its own. Before the game writes it (or without
// the game), the Insert key itself.
struct IdCardShared
{
    volatile LONG writer;
    volatile LONG held;
};

static int card_key_held(void)
{
    static IdCardShared *shared;
    static int told;
    if (!shared)
    {
        HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Local\\windowsloader-initiald-card");
        if (map)
        {
            shared = (IdCardShared *)MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(IdCardShared));
            CloseHandle(map); // the view keeps the memory; failed, the next try opens it again
        }
    }
    if (shared && shared->writer)
    {
        if (!told)
        {
            told = 1;
            wl_log("card unit: the card is put in by P1_Card, as the game reads it (controls.ini)");
        }
        return shared->held != 0;
    }
    return (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
}

static DWORD WINAPI key_thread(LPVOID)
{
    int was = 0;
    wl_nfc_set_section(SECTION);
    for (;;)
    {
        // A real card (CARD_READER): put on the PC's reader, it is put in the unit as Insert puts the
        // emulated one, under its access code (an Aime's, or made of a FeliCa's IDm as ArcServer does)
        if (wl_nfc_mode() != WL_NFC_EMULATED)
        {
            static unsigned last;
            WlNfcCard c;
            if (wl_nfc_card(&c) && c.serial != last && !g_cardInside && !g_stockerOut && InterlockedExchange(&g_insertHeld, 1) == 0)
            {
                last = c.serial;
                char digits[21];
                wl_nfc_access_digits(&c, digits);
                snprintf(g_realCode, sizeof g_realCode, "%s", digits);
                wl_log("card unit: real card %s on the reader: put in", digits);
                CloseHandle(CreateThread(NULL, 0, insert_thread, NULL, 0, NULL));
            }
            Sleep(100);
            continue;
        }
        int held = card_key_held();
        if (held && !was && !g_cardInside && !g_stockerOut && InterlockedExchange(&g_insertHeld, 1) == 0)
            CloseHandle(CreateThread(NULL, 0, insert_thread, NULL, 0, NULL));
        was = held;
        Sleep(50);
    }
}

// ------------------------------------------------------------------------------
// The unit
// ------------------------------------------------------------------------------
static void queue(const unsigned char *bytes, int n)
{
    if (g_outLength + n <= (int)sizeof g_out)
    {
        memcpy(g_out + g_outLength, bytes, n);
        g_outLength += n;
    }
}

// The card ejected: the player's (or the stocker's, once written: a card just bought) leaves the
// unit; a written one is saved under the player's access code
static void eject(void)
{
    g_ejected = GetTickCount();
    // Not told by the stock marker ("BML " at 0x10): it stays once the game has written its save
    if (g_cardDirty)
        save_card("ejected");
    else
        wl_log("card unit: card ejected%s", g_cardPlayer ? " (nothing new to save)" : "");
    g_cardInside = 0;
    g_stockerOut = 0;
    if (g_cardCode[0]) // a player's card leaves: the next one bought, without a card, is another player's
        g_cardCode[0] = g_realCode[0] = 0;
    InterlockedIncrement(&g_buyId); // the next card bought is another one
    blank_card();
}

// An RFID command (in D1): the answer's data, its result code first
static int rfid(const unsigned char *d, int n, unsigned char *a)
{
    unsigned char cmd = n > 0 ? d[0] : 0;
    switch (cmd)
    {
    case 0x4D: // request: the card's type, a word, its serial (the same while the card stays)
    {
        unsigned serial = g_serial;
        a[0] = 0x2B;
        a[1] = 0x00;
        a[2] = 0x01;
        a[3] = 0x00;
        a[4] = 0x01;
        a[5] = (unsigned char)(serial >> 24);
        a[6] = (unsigned char)(serial >> 16);
        a[7] = (unsigned char)(serial >> 8);
        a[8] = (unsigned char)serial;
        return 9;
    }
    case 0x0D: // read 16 blocks
    {
        unsigned block = n >= 3 ? (unsigned)(d[1] << 8 | d[2]) : 0;
        a[0] = 0x2B;
        for (int i = 0; i < 0x80; i++)
        {
            unsigned at = block * BLOCK + i;
            a[1 + i] = at < CARD_SIZE ? g_card[at] : 0xff;
        }
        return 0x81;
    }
    case 0xED: // the write pointer to block 0
        g_pointer = 0;
        a[0] = 0x3A;
        return 1;
    case 0x8D: // the write pointer moved on
    {
        unsigned count = n >= 3 ? (unsigned)(d[1] << 8 | d[2]) : 0;
        g_pointer += count;
        a[0] = 0x8B;
        a[1] = (unsigned char)(g_pointer >> 8);
        a[2] = (unsigned char)g_pointer;
        return 3;
    }
    case 0xCD: // write a block
        if (n >= 9 && g_pointer < BLOCKS)
        {
            memcpy(g_card + g_pointer * BLOCK, d + 1, BLOCK);
            g_cardDirty = 1;
            g_lastWrite = GetTickCount();
            static int logged;
            if (logged++ < 600)
                wl_log("card unit: block %u written", g_pointer);
            g_pointer++;
        }
        a[0] = 0x3A;
        return 1;
    default: // the reader's own commands (carrier, select, settings): done
        a[0] = 0x2B;
        a[1] = 0;
        a[2] = 0;
        return 3;
    }
}

static void answer(unsigned char command)
{
    unsigned char card = R_STOCKER;
    if (g_ejected && GetTickCount() - g_ejected < 2000)
        card |= R_SLOT;
    else if (g_cardInside)
        card |= R_INSIDE;
    unsigned char job = '0';
    if (command == 0x33 && !g_cardInside) // a card asked for: none put in
        job = '4';
    unsigned char extra[0x90];
    int extraN = 0;
    if (command == 0xD1)
        extraN = rfid(g_data, g_dataLength, extra);
    unsigned char r[0xa0];
    int n = 0;
    r[n++] = STX;
    r[n++] = (unsigned char)(6 + extraN);
    r[n++] = command;
    r[n++] = card;
    r[n++] = '0';
    r[n++] = job;
    for (int i = 0; i < extraN; i++)
        r[n++] = extra[i];
    r[n++] = ETX;
    unsigned char sum = 0;
    for (int i = 1; i < n; i++)
        sum ^= r[i];
    r[n++] = sum;
    queue(r, n);
}

static BOOL unit_write(const void *buffer, DWORD size, DWORD *written, LONGLONG offset)
{
    const unsigned char *b = (const unsigned char *)buffer;
    *written = size;
    EnterCriticalSection(&g_lock);
    for (DWORD i = 0; i < size; i++)
    {
        // Each ENQ is answered, the last command's state: picodaemon asks again while a command
        // runs (the cleaning, 0xa0). An RFID command's answer is made once (a write moves the pointer)
        if (g_inLength == 0 && b[i] == ENQ)
        {
            if (g_pending)
            {
                answer(g_command);
                if (g_command == 0xD1)
                    g_pending = 0;
            }
            continue;
        }
        if (g_inLength == 0 && b[i] != STX)
            continue;
        if (g_inLength < (int)sizeof g_in)
            g_in[g_inLength++] = b[i];
        // STX, the length, then that many bytes
        if (g_inLength >= 2 && g_inLength == g_in[1] + 2)
        {
            static int logged;
            if (g_in[2] != 0x20 && logged++ < 800)
            {
                char hex[3 * 24 + 1];
                int n = 0;
                for (int k = 0; k < g_inLength && k < 24; k++)
                    n += snprintf(hex + n, sizeof hex - n, "%02x ", g_in[k]);
                wl_log("card unit: command %02x: %s", g_in[2], hex);
            }
            g_command = g_in[2];
            // STX, length, command, 3 bytes, data, ETX, XOR
            g_dataLength = g_inLength - 8 > 0 ? g_inLength - 8 : 0;
            if (g_dataLength > (int)sizeof g_data)
                g_dataLength = sizeof g_data;
            memcpy(g_data, g_in + 6, g_dataLength);
            g_pending = 1;
            if (g_command == 0x80)
                eject();
            else if (g_command == 0x40 && !g_cardInside) // the stocker's card into the unit: a card bought
                g_stockerOut = 1;
            else if (g_command == 0x33) // a player's card asked for: no card being bought any more
                g_stockerOut = 0;
            g_inLength = 0;
            unsigned char ack = ACK;
            queue(&ack, 1);
        }
    }
    LeaveCriticalSection(&g_lock);
    return TRUE;
}

static BOOL unit_read(void *buffer, DWORD size, DWORD *read, LONGLONG offset)
{
    EnterCriticalSection(&g_lock);
    DWORD n = (DWORD)g_outLength < size ? (DWORD)g_outLength : size;
    memcpy(buffer, g_out, n);
    memmove(g_out, g_out + n, g_outLength - n);
    g_outLength -= n;
    LeaveCriticalSection(&g_lock);
    *read = n;
    return TRUE;
}

static DWORD unit_modem(void)
{
    return MS_CTS_ON | MS_DSR_ON;
}

static DWORD unit_waiting(void)
{
    return (DWORD)g_outLength;
}

// picodaemon tries COM2, then COM1 (+0x40d30c)
static WlVirtualDevice g_unit2 = {"COM2", NULL, unit_read, unit_write, unit_modem, unit_waiting};
static WlVirtualDevice g_unit1 = {"COM1", NULL, unit_read, unit_write, unit_modem, unit_waiting};

// ------------------------------------------------------------------------------
// The card's authentication in picodaemon (Initial D 8's, +0x402a70, thiscall, no argument): its
// anticollision and cryptographic check replaced by what it leaves once the card answered: block 0
// read into the shared memory (+0x86), its word at 0x2c (big-endian) at +0x1c, the value chosen at
// this+0x120 and the check's result (2, one of the values it accepts: (n + 4) % 6 == 0) at +2
// ------------------------------------------------------------------------------
typedef int(__fastcall *PicoRead)(void *self, void *edx, int block);
static PicoRead g_picoRead;

static int __fastcall pico_card_auth(unsigned char *self, void *edx)
{
    int r = g_picoRead(self, edx, 0);
    if (r)
        return r;
    unsigned char *shared = *(unsigned char **)(self + 0x110);
    const unsigned char *w = shared + 0x86 + 0x2c;
    *(unsigned *)(shared + 0x1c) = (unsigned)w[0] << 24 | (unsigned)w[1] << 16 | (unsigned)w[2] << 8 | w[3];
    *(unsigned *)(self + 0x120) = 1;
    shared[2] = 2;
    static int logged;
    if (logged++ < 20)
        wl_log("card unit: the card's authentication taken as passed");
    return 0;
}

static void pico_hooks(void)
{
    unsigned char *base = (unsigned char *)GetModuleHandleW(NULL);
    static const unsigned char authWas[] = {0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68};
    static const unsigned char readWas[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10};
    unsigned char *auth = base + 0x2a70, *read = base + 0x2220;
    if (memcmp(auth, authWas, sizeof authWas) || memcmp(read, readWas, sizeof readWas))
    {
        wl_log("card unit: not Initial D 8's picodaemon: the card's authentication left as it is");
        return;
    }
    g_picoRead = (PicoRead)read;
    void *unused = NULL;
    wl_hook_code(auth, (void *)pico_card_auth, &unused, "picodaemon's card authentication (+0x402a70)");
}

// picodaemon waits on its own between the unit's answers (about 100 ms before each ENQ, 500 ms per
// page read), for the real unit's motor and radio: Initial D 6's and 7's card takes some 20 s to read
// so. The emulated unit answers at once: the waits are cut to a tenth.
static void(WINAPI *opico_Sleep)(DWORD);
static void WINAPI pico_Sleep(DWORD ms)
{
    opico_Sleep(ms >= 50 && ms <= 1000 ? ms / 10 : ms);
}

// The settings read (wl_game_settings): the card Insert puts in, or a guest's play
static void cardrw_settings(void)
{
    char code[24];
    access_code(code, sizeof code);
    if (code[0])
        wl_log("game: the card reader-writer's daemon (picodaemon.exe): Insert puts card %s in (%s)", code,
               server_on() ? "kept on ArcServer" : "kept beside the game");
    else
        wl_log("game: the card reader-writer's daemon (picodaemon.exe): no card number set (AIME_ACCESS_CODE): "
               "guest play, Insert puts no card in");
}

int wl_game_cardrw(const wchar_t *exePath, const char **name, const char **title)
{
    const wchar_t *base = wcsrchr(exePath, L'\\');
    base = base ? base + 1 : exePath;
    if (_wcsicmp(base, L"picodaemon.exe"))
        return 0;
    *name = "picodaemon";
    *title = "picodaemon (Initial D card reader-writer)";
    // Its writes with the game's, in the write folder (WRITE_DIR\initiald6, 7 or 8, ringedge.cpp's
    // names): the game is told by the launcher, its program's gameid (Initial D 6's decrypted
    // program, id6_dump_.exe, has none)
    const wchar_t *game = wl_game_companion_of();
    int id8 = 0;
    if (game && (wcsstr(game, L"SBUU") || wcsstr(game, L"id6_dump")))
    {
        // Initial D 6: the same picodaemon as Initial D 7's, its card on the server under its own name
        wl_game_set_write_name("initiald6");
        SECTION = "Game.initiald6";
        ROUTE = "id6";
        id8 = 1;
    }
    else if (game && wcsstr(game, L"SBYD"))
    {
        // Initial D 7's picodaemon authenticates the card with the unit itself (a 2D select carrying
        // the value worked out from its serial, +0x4022E0), which the emulated unit takes as it is:
        // only Initial D 8's needs pico_hooks. Its card on the server under its own name.
        wl_game_set_write_name("initiald7");
        SECTION = "Game.initiald7";
        ROUTE = "id7";
        id8 = 1;
    }
    else if (game && wcsstr(game, L"SBZZ"))
    {
        wl_game_set_write_name("initiald8");
        id8 = 1;
    }
    InitializeCriticalSection(&g_lock);
    InitializeCriticalSection(&g_saveLock);
    blank_card();
    wl_vdev_register(&g_unit2);
    wl_vdev_register(&g_unit1);
    if (id8)
    {
        if (!strcmp(ROUTE, "id8"))
            pico_hooks();
        if (wl_patch_iat(GetModuleHandleW(NULL), "kernel32.dll", "Sleep", (void *)pico_Sleep, (void **)&opico_Sleep))
            wl_log("card unit: picodaemon's waits between the unit's answers cut to a tenth");
        CloseHandle(CreateThread(NULL, 0, key_thread, NULL, 0, NULL));
        CloseHandle(CreateThread(NULL, 0, autosave_thread, NULL, 0, NULL));
        // The game is recognized before the settings file is known (dllmain.cpp): the access code
        // read here was always "", a guest told even with AIME_ACCESS_CODE set. Told once it is read
        wl_game_on_settings(cardrw_settings);
    }
    else
        wl_log("game: the card reader-writer's daemon (picodaemon.exe), no card inserted");
    return 1;
}
