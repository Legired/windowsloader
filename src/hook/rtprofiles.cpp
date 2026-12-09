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

// Batman (Raw Thrills, 2013) opens a player's profile by a PIN typed on the cabinet's keypad: the
// profile is the file RuntimeData\Profiles\<PIN>.txt (sdaemon.exe +0x2da220 reads it, +0x2dad00 writes
// it with two backups, +0x119a60's "<name>.txt", "<name>_back1.txt", "<name>_back2.txt"), the PIN
// alone telling whose it is. Here an Aime card takes the PIN's place:
// - the card: the emulated one (P1_Card, Insert; its access code [Game.batman] AIME_ACCESS_CODE) or a
//   real one on the PC's reader (CARD_READER, nfcreader.cpp)
// - its PIN: PIN_DIGITS digits made of the access code (FNV-1a, the first one not 0), typed on the
//   keypad for the player, then #, once the game lets the player sign in: on the mission's choice
//   ("use keypad to sign in") a key opens the PIN's entry, not kept; then the PIN (the card can be
//   put on the reader before: kept CARD_WAIT seconds). A new profile then asks the player's name (the
//   wheel), as the game does
// - the profile on ArcServer ([Game.batman] ARCSERVER host:port, the routes of
//   src/ArcServer.RawThrills in artemis-cs): GET /rawthrills/profile/batman/<access code> when the
//   card is put on the reader, the three files written from it (404: none yet, the game makes it; a
//   profile of this PC the server does not have is sent to it); PUT of the profile each time the game
//   writes it (its main file), again later when the server could not be reached
//
// Dirty Drivin' (rawthrills.cpp) the same way: RuntimeData\Profiles\<PIN>.txt and <PIN>.bak (+0x406780),
// the PIN typed on the track, truck or gearbox choice (a key opens its entry, that key kept: mode 2)
// and in the entry; ProfileTocData.txt does not list the PINs, the file alone is the profile
//
// The Fast and the Furious, Drift, SuperCars (rawthrills.cpp): every player's record in one file
// (money_players.pdt, mp.pdt), read again by the game at each look up and write: the card's record
// kept on ArcServer, put in the file when the card is put on the reader, sent when the game changes it
//
// Wacky Races (taito.cpp): no PIN, its password kept in the card's file RuntimeData\Profiles\<PIN>.txt,
// which the module reads and writes itself (wl_rtprofiles_card, _load, _save); nothing typed

#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "hooks.h"
#include "log.h"
#include "nfcreader.h"
#include "rtprofiles.h"
#include "settings.h"

static const int PIN_DIGITS = 8;
static const DWORD CARD_WAIT = 60000;       // ms a card waits for the PIN screen
static const DWORD KEY_DOWN = 120, KEY_UP = 120; // ms each key is held, then released
static const DWORD RETRY = 30000;           // ms between two tries to send a profile

static char g_game[32];
static int (*g_pinMode)(void); // 0, 1 a key opens the PIN's entry, 2 the entry
static int (*g_cardHeld)(void);
static wchar_t g_host[256];
static INTERNET_PORT g_port;
static wchar_t g_folder[MAX_PATH]; // the game's RuntimeData\Profiles
static const wchar_t *g_suffix[3] = {L".txt", L"_back1.txt", L"_back2.txt"}; // the profile's files: <PIN><suffix>
static int g_copies = 3;
// Or every player's record in one file of the game (The Fast and the Furious, Drift, SuperCars,
// Nicktoons: <magic> <count> then records; the record's PIN text at its start)
static wchar_t g_db[MAX_PATH]; // the file, its name in the game's folder; empty: the profile's files
static DWORD g_dbHeader, g_dbRecord, g_dbRecords, g_dbAge; // its sizes, the record's age (a dword)
static unsigned char *g_sent; // the record last sent (its age 0)

// What the card types, read by the board's thread
static CRITICAL_SECTION g_lock;
static char g_typing[PIN_DIGITS + 2]; // the PIN then #, typed while the game asks it
static int g_typed;                   // keys done
static DWORD g_typingSince;           // the card put on the reader
static DWORD g_keyStart;              // the current key's start, 0 none
static int g_opening;                 // the current key opens the entry
static DWORD g_openedAt;              // the last key that opened it
static DWORD g_putAt;                 // the card put on the reader (its profile taken from the server)

// The profile watched for the server: the card's access code and PIN
static char g_access[21], g_pin[PIN_DIGITS + 1];
static FILETIME g_lastWrite;
static int g_dirty;        // its last write not sent yet
static DWORD g_lastTry;    // the last try to send it

static void make_pin(const char *access, char *pin)
{
    unsigned long long h = 1469598103934665603ULL;
    for (const char *p = access; *p; p++)
        h = (h ^ (unsigned char)*p) * 1099511628211ULL;
    unsigned long long span = 9;
    for (int i = 1; i < PIN_DIGITS; i++)
        span *= 10;
    unsigned long long v = span / 9 + h % span; // PIN_DIGITS digits, the first one not 0
    snprintf(pin, PIN_DIGITS + 1, "%llu", v);
}

// The profile's three files
static void profile_path(const char *pin, int copy, wchar_t *out, size_t size)
{
    wchar_t raw[MAX_PATH * 2];
    _snwprintf_s(raw, _TRUNCATE, L"%s\\%S%s", g_folder, pin, g_suffix[copy]);
    wchar_t buf[MAX_PATH * 2];
    const wchar_t *p = wl_files_read_path(raw, buf, sizeof buf / sizeof buf[0]);
    wcsncpy_s(out, size, p, _TRUNCATE);
}

static unsigned char *read_file(const wchar_t *path, DWORD *size, FILETIME *written)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return NULL;
    DWORD n = GetFileSize(f, NULL), got = 0;
    unsigned char *data = n != INVALID_FILE_SIZE && n < (1u << 20) ? (unsigned char *)malloc(n + 1) : NULL;
    if (data && (!ReadFile(f, data, n, &got, NULL) || got != n))
    {
        free(data);
        data = NULL;
    }
    if (written)
        GetFileTime(f, NULL, NULL, written);
    CloseHandle(f);
    *size = n;
    return data;
}

static int write_file(const wchar_t *raw, const unsigned char *data, DWORD size)
{
    wchar_t buf[MAX_PATH * 2];
    const wchar_t *path = wl_files_write_path(raw, buf, sizeof buf / sizeof buf[0]);
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    DWORD put = 0;
    int ok = WriteFile(f, data, size, &put, NULL) && put == size;
    CloseHandle(f);
    return ok;
}

// One request to ArcServer: its status (0 not reached), the answer's body in *body (malloc'd)
static int http(const wchar_t *verb, const char *access, const unsigned char *send, DWORD sendSize, unsigned char **body, DWORD *bodySize)
{
    if (body)
        *body = NULL, *bodySize = 0;
    if (!g_host[0])
        return 0;
    wchar_t path[128];
    _snwprintf_s(path, _TRUNCATE, L"/rawthrills/profile/%S/%S", g_game, access);
    int status = 0;
    HINTERNET s = WinHttpOpen(L"windowsloader", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET c = s ? WinHttpConnect(s, g_host, g_port, 0) : NULL;
    HINTERNET r = c ? WinHttpOpenRequest(c, verb, path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0) : NULL;
    if (r)
    {
        WinHttpSetTimeouts(r, 3000, 3000, 5000, 5000);
        const wchar_t *type = send ? L"Content-Type: application/octet-stream" : WINHTTP_NO_ADDITIONAL_HEADERS;
        if (WinHttpSendRequest(r, type, send ? (DWORD)-1L : 0, (void *)send, sendSize, sendSize, 0) && WinHttpReceiveResponse(r, NULL))
        {
            DWORD code = 0, len = sizeof code;
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &len,
                                WINHTTP_NO_HEADER_INDEX);
            status = (int)code;
            if (body && status == 200)
            {
                DWORD have = 0, cap = 0, avail = 0;
                unsigned char *b = NULL;
                while (WinHttpQueryDataAvailable(r, &avail) && avail)
                {
                    if (have + avail > cap)
                    {
                        cap = (have + avail) * 2;
                        unsigned char *nb = (unsigned char *)realloc(b, cap);
                        if (!nb)
                            break;
                        b = nb;
                    }
                    DWORD got = 0;
                    if (!WinHttpReadData(r, b + have, avail, &got) || !got)
                        break;
                    have += got;
                }
                *body = b, *bodySize = have;
            }
        }
    }
    if (r)
        WinHttpCloseHandle(r);
    if (c)
        WinHttpCloseHandle(c);
    if (s)
        WinHttpCloseHandle(s);
    return status;
}

// The file the game writes the profile in: its main file, or the records' file
static void watched_path(const char *pin, wchar_t *out, size_t size)
{
    if (!g_db[0])
    {
        profile_path(pin, 0, out, size);
        return;
    }
    wchar_t buf[MAX_PATH * 2];
    const wchar_t *p = wl_files_read_path(g_db, buf, sizeof buf / sizeof buf[0]);
    wcsncpy_s(out, size, p, _TRUNCATE);
}

// The records' file read: NULL when it is not one of the game's
static unsigned char *read_db(DWORD *size, FILETIME *written)
{
    wchar_t path[MAX_PATH * 2];
    watched_path("", path, sizeof path / sizeof path[0]);
    unsigned char *db = read_file(path, size, written);
    if (db && *size != g_dbHeader + g_dbRecord * g_dbRecords)
    {
        wl_log("rtprofiles: %s: %S is %lu bytes, not %lu: left alone", g_game, path, *size, g_dbHeader + g_dbRecord * g_dbRecords);
        free(db);
        db = NULL;
    }
    return db;
}

// The PIN's record in the file, -1 none
static int find_record(const unsigned char *db, const char *pin)
{
    size_t n = strlen(pin);
    for (DWORD i = 0; i < g_dbRecords; i++)
    {
        const unsigned char *r = db + g_dbHeader + i * g_dbRecord;
        if (!memcmp(r, pin, n + 1))
            return (int)i;
    }
    return -1;
}

// The profile kept on this PC (malloc'd, NULL none): its file, or its record, its age 0 (the game
// makes every other record older at each write)
static unsigned char *local_profile(const char *pin, DWORD *size, FILETIME *written)
{
    wchar_t path[MAX_PATH * 2];
    if (!g_db[0])
    {
        profile_path(pin, 0, path, sizeof path / sizeof path[0]);
        return read_file(path, size, written);
    }
    DWORD dbSize = 0;
    unsigned char *db = read_db(&dbSize, written);
    int i = db ? find_record(db, pin) : -1;
    unsigned char *r = NULL;
    if (i >= 0 && (r = (unsigned char *)malloc(g_dbRecord)) != NULL)
    {
        memcpy(r, db + g_dbHeader + i * g_dbRecord, g_dbRecord);
        memset(r + g_dbAge, 0, 4);
        *size = g_dbRecord;
    }
    free(db);
    return r;
}

// The server's profile written on this PC: its files, or its record (in place of the PIN's, else in
// a free one, else in the oldest, as the game does)
static int put_profile(const char *pin, const unsigned char *data, DWORD size)
{
    if (!g_db[0])
    {
        CreateDirectoryW(g_folder, NULL);
        int ok = 1;
        for (int copy = 0; copy < g_copies; copy++)
        {
            wchar_t raw[MAX_PATH * 2];
            _snwprintf_s(raw, _TRUNCATE, L"%s\\%S%s", g_folder, pin, g_suffix[copy]);
            ok &= write_file(raw, data, size);
        }
        return ok;
    }
    if (size != g_dbRecord || memcmp(data, pin, strlen(pin) + 1))
    {
        wl_log("rtprofiles: %s: the server's record (%lu bytes) is not the PIN %s's: not used", g_game, size, pin);
        return 0;
    }
    DWORD dbSize = 0;
    unsigned char *db = read_db(&dbSize, NULL);
    if (!db)
        return 0;
    int i = find_record(db, pin);
    if (i < 0)
    {
        DWORD oldest = 0;
        for (DWORD j = 0; j < g_dbRecords && i < 0; j++)
            if (!db[g_dbHeader + j * g_dbRecord])
            {
                i = (int)j;
                (*(DWORD *)(db + 4))++; // the records used
            }
        for (DWORD j = 0; j < g_dbRecords && i < 0; j++)
            if (*(DWORD *)(db + g_dbHeader + j * g_dbRecord + g_dbAge) >= oldest)
                oldest = *(DWORD *)(db + g_dbHeader + j * g_dbRecord + g_dbAge), i = (int)j;
    }
    memcpy(db + g_dbHeader + i * g_dbRecord, data, g_dbRecord);
    memset(db + g_dbHeader + i * g_dbRecord + g_dbAge, 0, 4);
    int ok = write_file(g_db, db, dbSize);
    free(db);
    return ok;
}

// The profile sent to the server: 1 sent (or nothing to send)
static int send_profile(void)
{
    DWORD size = 0;
    unsigned char *data = local_profile(g_pin, &size, NULL);
    if (!data)
        return 1;
    if (g_db[0] && g_sent && !memcmp(g_sent, data, g_dbRecord))
    {
        free(data); // another player's record written: this one the same
        return 1;
    }
    int status = http(L"PUT", g_access, data, size, NULL, NULL);
    if (status == 200)
    {
        wl_log("rtprofiles: %s: profile %s sent to ArcServer (card %s, %lu bytes)", g_game, g_pin, g_access, size);
        if (g_db[0])
        {
            free(g_sent);
            g_sent = data;
        }
        else
            free(data);
        return 1;
    }
    free(data);
    wl_log("rtprofiles: %s: profile %s not sent to ArcServer (%d), tried again later", g_game, g_pin, status);
    return 0;
}

// A card put on the reader: its profile taken from the server, its PIN typed
static void card_put(const char *access)
{
    char pin[PIN_DIGITS + 1];
    make_pin(access, pin);
    if (g_access[0] && g_dirty)
        send_profile(); // the card before's last write
    wl_log("rtprofiles: %s: card %s on the reader, its PIN %s", g_game, access, pin);
    unsigned char *data = NULL;
    DWORD size = 0;
    int status = g_host[0] ? http(L"GET", access, NULL, 0, &data, &size) : -1;
    if (status == 200 && data && size)
    {
        DWORD localSize = 0;
        unsigned char *local = local_profile(pin, &localSize, NULL);
        int same = local && localSize == size && !memcmp(local, data, size);
        free(local);
        if (!same)
        {
            int ok = put_profile(pin, data, size);
            wl_log("rtprofiles: %s: profile %s taken from ArcServer (%lu bytes)%s", g_game, pin, size, ok ? "" : ": NOT written");
        }
        else
            wl_log("rtprofiles: %s: profile %s the same as ArcServer's", g_game, pin);
    }
    else if (status == 404)
        wl_log("rtprofiles: %s: ArcServer has no profile for card %s yet", g_game, access);
    else if (status != -1)
        wl_log("rtprofiles: %s: ArcServer not reached (%d): the profile of this PC, if any", g_game, status);
    EnterCriticalSection(&g_lock);
    strcpy_s(g_access, sizeof g_access, access);
    strcpy_s(g_pin, sizeof g_pin, pin);
    free(g_sent);
    g_sent = NULL;
    if (g_db[0] && status == 200 && size == g_dbRecord && (g_sent = (unsigned char *)malloc(size)) != NULL)
    {
        memcpy(g_sent, data, size); // the server's: not sent back
        memset(g_sent + g_dbAge, 0, 4);
    }
    free(data);
    DWORD localSize = 0;
    unsigned char *local = local_profile(pin, &localSize, &g_lastWrite);
    g_dirty = local && status == 404; // a profile of this PC the server does not have: sent
    if (!local && !g_db[0])
        memset(&g_lastWrite, 0, sizeof g_lastWrite);
    free(local);
    if (g_pinMode)
        snprintf(g_typing, sizeof g_typing, "%s#", pin);
    else
        g_typing[0] = 0; // the module reads the profile itself
    g_putAt = GetTickCount();
    g_typed = 0;
    g_keyStart = 0;
    g_typingSince = GetTickCount();
    LeaveCriticalSection(&g_lock);
}

char wl_rtprofiles_key(void)
{
    if (!g_typing[0])
        return 0;
    char key = 0;
    EnterCriticalSection(&g_lock);
    DWORD now = GetTickCount();
    int length = (int)strlen(g_typing);
    if (g_typed >= length || (!g_keyStart && now - g_typingSince > CARD_WAIT))
    {
        if (g_typed < length)
            wl_log("rtprofiles: %s: no sign in within %lu s: the card's PIN not typed", g_game, CARD_WAIT / 1000);
        g_typing[0] = 0;
    }
    else
    {
        if (!g_keyStart)
        {
            int mode = g_pinMode ? g_pinMode() : 0;
            if (mode == 2)
            {
                if (!g_typed)
                    wl_log("rtprofiles: %s: the game asks the PIN: the card's typed", g_game);
                g_keyStart = now, g_opening = 0;
            }
            else if (mode == 1 && now - g_openedAt > 2000)
            {
                // "use keypad to sign in": a key opens the PIN's entry (that key not kept)
                g_typed = 0;
                g_keyStart = now, g_opening = 1, g_openedAt = now;
            }
            else if (mode != 2)
                g_typed = 0; // an entry left before its end: typed again from its start
        }
        if (g_keyStart)
        {
            DWORD t = now - g_keyStart;
            if (t < KEY_DOWN)
                key = g_opening ? '0' : g_typing[g_typed];
            else if (t >= KEY_DOWN + KEY_UP)
            {
                if (!g_opening)
                    g_typed++;
                g_keyStart = 0;
            }
        }
    }
    LeaveCriticalSection(&g_lock);
    return key;
}

static DWORD WINAPI rt_thread(void *)
{
    int wasHeld = 0;
    unsigned serial = 0;
    int real = wl_nfc_mode() != WL_NFC_EMULATED;
    for (;;)
    {
        Sleep(50);
        // the card
        char access[21] = "";
        if (real)
        {
            WlNfcCard card;
            if (wl_nfc_card(&card) && card.serial != serial)
            {
                serial = card.serial;
                wl_nfc_access_digits(&card, access);
            }
        }
        else
        {
            int held = g_cardHeld && g_cardHeld();
            if (held && !wasHeld)
            {
                char code[64] = "";
                wl_game_option("AIME_ACCESS_CODE", code, sizeof code);
                int n = wl_card_access_digits(code, access);
                if (n == 0)
                    wl_log("rtprofiles: %s: no card number set (AIME_ACCESS_CODE): no card, the game's own PIN", g_game);
                else if (n != 20)
                {
                    wl_log("rtprofiles: %s: AIME_ACCESS_CODE \"%s\" is not 20 digits: no card", g_game, code);
                    access[0] = 0;
                }
            }
            wasHeld = held;
        }
        if (access[0])
            card_put(access);
        // the profile written by the game: sent
        if (!g_access[0])
            continue;
        wchar_t path[MAX_PATH * 2];
        watched_path(g_pin, path, sizeof path / sizeof path[0]);
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (GetFileAttributesExW(path, GetFileExInfoStandard, &a) && CompareFileTime(&a.ftLastWriteTime, &g_lastWrite))
        {
            // once the game is done with it (its backups written after it)
            ULARGE_INTEGER w, now;
            w.LowPart = a.ftLastWriteTime.dwLowDateTime, w.HighPart = a.ftLastWriteTime.dwHighDateTime;
            FILETIME ft;
            GetSystemTimeAsFileTime(&ft);
            now.LowPart = ft.dwLowDateTime, now.HighPart = ft.dwHighDateTime;
            if (now.QuadPart - w.QuadPart >= 10000000ULL)
            {
                g_lastWrite = a.ftLastWriteTime;
                g_dirty = 1;
                g_lastTry = 0;
            }
        }
        if (g_dirty && (!g_lastTry || GetTickCount() - g_lastTry >= RETRY))
        {
            g_lastTry = GetTickCount();
            if (!g_host[0] || send_profile())
                g_dirty = 0;
        }
    }
}

int wl_rtprofiles_card(char *pin, size_t size, unsigned long *since)
{
    if (!g_game[0])
        return 0;
    EnterCriticalSection(&g_lock);
    int on = g_pin[0] != 0;
    if (on)
    {
        strcpy_s(pin, size, g_pin);
        *since = g_putAt;
    }
    LeaveCriticalSection(&g_lock);
    return on;
}

unsigned char *wl_rtprofiles_load(const char *pin, unsigned long *size)
{
    DWORD n = 0;
    unsigned char *data = local_profile(pin, &n, NULL);
    *size = n;
    return data;
}

int wl_rtprofiles_save(const char *pin, const void *data, unsigned long size)
{
    return put_profile(pin, (const unsigned char *)data, size);
}

void wl_rtprofiles_files(const wchar_t *main, const wchar_t *backup1, const wchar_t *backup2)
{
    g_suffix[0] = main, g_suffix[1] = backup1, g_suffix[2] = backup2;
    g_copies = backup2 ? 3 : backup1 ? 2 : 1;
}

void wl_rtprofiles_records(const wchar_t *file, unsigned header, unsigned record, unsigned records, unsigned age)
{
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    wchar_t *slash = wcsrchr(exe, L'\\');
    if (slash)
        *slash = 0;
    _snwprintf_s(g_db, _TRUNCATE, L"%s\\%s", exe, file);
    g_dbHeader = header, g_dbRecord = record, g_dbRecords = records, g_dbAge = age;
}

void wl_rtprofiles_start(const char *game, int (*pinMode)(void), int (*cardHeld)(void))
{
    strcpy_s(g_game, sizeof g_game, game);
    g_pinMode = pinMode;
    g_cardHeld = cardHeld;
    InitializeCriticalSection(&g_lock);
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    wchar_t *slash = wcsrchr(exe, L'\\');
    if (slash)
        *slash = 0;
    _snwprintf_s(g_folder, _TRUNCATE, L"%s\\RuntimeData\\Profiles", exe);
    char server[256] = "";
    wl_game_option("ARCSERVER", server, sizeof server);
    char *colon = strrchr(server, ':');
    g_port = 80;
    if (colon)
    {
        *colon = 0;
        g_port = (INTERNET_PORT)atoi(colon + 1);
    }
    MultiByteToWideChar(CP_ACP, 0, server, -1, g_host, (int)(sizeof g_host / sizeof g_host[0]));
    wl_log("rtprofiles: %s: the profiles opened by an Aime card (%s), %s", game, wl_nfc_mode() == WL_NFC_EMULATED ? "the emulated card, P1_Card" : "the real reader",
           server[0] ? "kept on ArcServer" : "kept on this PC only (ARCSERVER empty)");
    if (server[0])
        wl_log("rtprofiles: %s: ArcServer %s:%u", game, server, (unsigned)g_port);
    CloseHandle(CreateThread(NULL, 0, rt_thread, NULL, 0, NULL));
}
