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

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "hooks.h"
#include "filecrc.h"
#include "lang.h"
#include "log.h"
#include "settings.h"
#include "vscreen.h"
#include "wlshared.h"

static const char *g_name = "unknown";
static const char *g_title = WL_N("jeu inconnu"); // translated where it is shown (menu.cpp)
static const char *g_controls, *g_motor;
static void (*g_onSettings)(void);

unsigned long wl_game_exe_crc32(void)
{
    static DWORD crc;
    static int read;
    if (!read)
    {
        read = 1;
        // a copy of the program running (writedir.h: more than 2 GB): GetModuleFileName gives the
        // game's own program (system.cpp's wl_game_exe_hooks)
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        crc = wl_file_crc32(exe);
    }
    return crc;
}

const char *wl_game_name(void)
{
    return g_name;
}

const char *wl_game_title(void)
{
    return g_title;
}

const wchar_t *wl_game_companion_of(void)
{
    static wchar_t of[MAX_PATH];
    static int read;
    if (!read)
    {
        read = 1;
        if (!GetEnvironmentVariableW(WL_ENV_COMPANION_OF, of, MAX_PATH))
            of[0] = 0;
    }
    return of[0] ? of : NULL;
}

static const char *g_writeName;
static const char *(*g_writeNameOf)(void);

// Asked once the settings are read (WRITE_DIR's folder): the module's own when it gives one
const char *wl_game_write_name(void)
{
    const char *of = g_writeNameOf ? g_writeNameOf() : NULL;
    return of ? of : g_writeName ? g_writeName : g_name;
}

void wl_game_set_write_name_of(const char *(*fn)(void))
{
    g_writeNameOf = fn;
}

void wl_game_set_write_name(const char *name)
{
    g_writeName = name;
}

void wl_game_set_boards(const char *controls, const char *motor)
{
    g_controls = controls;
    g_motor = motor;
    wl_log("game: %s; %s", controls ? controls : "no controls board", motor ? motor : "no motor board");
}

const char *wl_game_controls(void)
{
    return g_controls;
}

const char *wl_game_motor(void)
{
    return g_motor;
}

void wl_game_init(void)
{
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (wl_game_segarally3(exe))
    {
        g_name = "segarally3";
        g_title = "Sega Rally 3";
    }
    else if (wl_game_fordracing(exe, &g_title))
        g_name = "fordracing";
    else if (!wl_game_daytona(exe, &g_name, &g_title) && !wl_game_codemasters(exe, &g_name, &g_title) &&
             !wl_game_ringedge(exe, &g_name, &g_title) && !wl_game_taito(exe, &g_name, &g_title) &&
             !wl_game_konami(exe, &g_name, &g_title) && !wl_game_roadfighters3d(exe, &g_name, &g_title) &&
             !wl_game_thrilldrive4(exe, &g_name, &g_title) && !wl_game_globalvr(exe, &g_name, &g_title) &&
             !wl_game_triotech(exe, &g_name, &g_title) &&
             !wl_game_namco(exe, &g_name, &g_title) && !wl_game_unis(exe, &g_name, &g_title) &&
             !wl_game_alls(exe, &g_name, &g_title) && !wl_game_stormracer(exe, &g_name, &g_title) &&
             !wl_game_cardrw(exe, &g_name, &g_title) && !wl_game_wahlap(exe, &g_name, &g_title) &&
             !wl_game_uniana(exe, &g_name, &g_title) && !wl_game_rawthrills(exe, &g_name, &g_title))
        wl_log("game not recognized: observing only");
}

void wl_game_on_settings(void (*fn)(void))
{
    g_onSettings = fn;
}

// ------------------------------------------------------------------------------
// A Japanese game's text: its conversions take the system's code page (1252 on a French Windows)
// where it wants Shift-JIS (932). Initial D Zero's half-width text made full-width (LCMapString, the
// fonts having only full-width letters: the player's name, the shop's, the version) came out as
// white squares; Initial D 8's text gave characters its fonts lack, and a glyph never made crashed it
// ------------------------------------------------------------------------------

#define JP_CP 932
#define JP_LCID 0x0411 // ja-JP
static int(WINAPI *oMultiByteToWideChar)(UINT, DWORD, LPCCH, int, LPWSTR, int);
static int(WINAPI *oWideCharToMultiByte)(UINT, DWORD, LPCWCH, int, LPSTR, int, LPCCH, LPBOOL);
static int(WINAPI *oLCMapStringA)(LCID, DWORD, LPCSTR, int, LPSTR, int);
static int(WINAPI *oLCMapStringW)(LCID, DWORD, LPCWSTR, int, LPWSTR, int);

static UINT jp_cp(UINT cp)
{
    return cp == CP_ACP || cp == CP_OEMCP || cp == CP_THREAD_ACP ? JP_CP : cp;
}

static int WINAPI jp_MultiByteToWideChar(UINT cp, DWORD flags, LPCCH s, int n, LPWSTR w, int wn)
{
    return oMultiByteToWideChar(jp_cp(cp), flags, s, n, w, wn);
}

static int WINAPI jp_WideCharToMultiByte(UINT cp, DWORD flags, LPCWCH w, int wn, LPSTR s, int n, LPCCH def, LPBOOL used)
{
    return oWideCharToMultiByte(jp_cp(cp), flags, w, wn, s, n, def, used);
}

static int WINAPI jp_LCMapStringW(LCID lcid, DWORD flags, LPCWSTR s, int n, LPWSTR d, int dn)
{
    return oLCMapStringW(JP_LCID, flags, s, n, d, dn);
}

// The A version through the W one, in Shift-JIS
static int WINAPI jp_LCMapStringA(LCID lcid, DWORD flags, LPCSTR s, int n, LPSTR d, int dn)
{
    if (flags & LCMAP_SORTKEY)
        return oLCMapStringA(JP_LCID, flags, s, n, d, dn);
    WCHAR in[1024], out[1024];
    int wn = oMultiByteToWideChar(JP_CP, 0, s, n, in, 1024);
    if (wn <= 0)
        return oLCMapStringA(JP_LCID, flags, s, n, d, dn);
    int on = oLCMapStringW(JP_LCID, flags, in, wn, out, 1024);
    if (on <= 0)
        return 0;
    return oWideCharToMultiByte(JP_CP, 0, out, on, d, dn, NULL, NULL);
}

void wl_game_japanese_text(const wchar_t *crtDll)
{
    HMODULE exe = GetModuleHandleW(NULL);
    int a = wl_patch_iat(exe, "kernel32.dll", "MultiByteToWideChar", (void *)jp_MultiByteToWideChar, (void **)&oMultiByteToWideChar);
    int b = wl_patch_iat(exe, "kernel32.dll", "WideCharToMultiByte", (void *)jp_WideCharToMultiByte, (void **)&oWideCharToMultiByte);
    int c = wl_patch_iat(exe, "kernel32.dll", "LCMapStringA", (void *)jp_LCMapStringA, (void **)&oLCMapStringA);
    int d = wl_patch_iat(exe, "kernel32.dll", "LCMapStringW", (void *)jp_LCMapStringW, (void **)&oLCMapStringW);
    if (!oMultiByteToWideChar)
        oMultiByteToWideChar = MultiByteToWideChar;
    if (!oWideCharToMultiByte)
        oWideCharToMultiByte = WideCharToMultiByte;
    if (!oLCMapStringW)
        oLCMapStringW = LCMapStringW;
    if (!oLCMapStringA)
        oLCMapStringA = LCMapStringA;
    // The C runtime's locale (mbstowcs, _ismbblead): Japanese
    int crt = 0;
    HMODULE msvcr = GetModuleHandleW(crtDll);
    if (msvcr)
    {
        typedef char *(__cdecl * SetLocale)(int, const char *);
        typedef int(__cdecl * SetMbcp)(int);
        SetLocale setlocale_ = (SetLocale)GetProcAddress(msvcr, "setlocale");
        SetMbcp setmbcp = (SetMbcp)GetProcAddress(msvcr, "_setmbcp");
        if (setlocale_)
            crt = setlocale_(0 /* LC_ALL */, "Japanese_Japan.932") != NULL;
        if (setmbcp)
            setmbcp(JP_CP);
    }
    wl_log("game: the game's text in Shift-JIS (code page 932): MultiByteToWideChar %d, WideCharToMultiByte %d, LCMapStringA %d, "
           "LCMapStringW %d, %S locale %d",
           a, b, c, d, crtDll, crt);
}

// ------------------------------------------------------------------------------
// The game's own options
// ------------------------------------------------------------------------------

#define MAX_OPTIONS 32

static WlGameOption g_options[MAX_OPTIONS]; // the module's table, with its callbacks
static int g_optionCount;
static char g_started[MAX_OPTIONS][WL_OPTION_VALUE_SIZE], g_edited[MAX_OPTIONS][WL_OPTION_VALUE_SIZE];
static char g_section[64];

void wl_game_set_options(const WlGameOption *options, int count)
{
    g_optionCount = count < MAX_OPTIONS ? count : MAX_OPTIONS;
    for (int i = 0; i < g_optionCount; i++)
        g_options[i] = options[i];
}

void wl_game_use_options(const char *table)
{
    int count;
    const WlGameOption *options = wl_game_options_table(table, &count);
    if (!options)
        wl_log("game: no options table \"%s\" (gameoptions.cpp)", table);
    wl_game_set_options(options, count);
}

void wl_game_option_hooks(const char *key, void (*apply)(const char *value), const WlOptionChoice *(*list)(void))
{
    for (int i = 0; i < g_optionCount; i++)
        if (!_stricmp(g_options[i].key, key))
        {
            g_options[i].apply = apply;
            g_options[i].list = list;
            return;
        }
    wl_log("game: no option %s for its callbacks", key);
}

const char *wl_game_option_section(void)
{
    if (!g_section[0])
        snprintf(g_section, sizeof g_section, "Game.%s", g_name);
    return g_section;
}

static const WlGameOption *find_option(const char *key)
{
    for (int i = 0; i < g_optionCount; i++)
        if (!_stricmp(g_options[i].key, key))
            return &g_options[i];
    return NULL;
}

void wl_game_option(const char *key, char *out, size_t size)
{
    const WlGameOption *o = find_option(key);
    wl_settings_get(wl_game_option_section(), key, o && o->def ? o->def : "", out, size);
}

int wl_card_access_digits(const char *text, char out[21])
{
    int n = 0;
    for (const char *p = text ? text : ""; *p && n < 20; p++)
        if (*p >= '0' && *p <= '9')
            out[n++] = *p;
    out[n] = 0;
    // The old default's FNV-1a hash (the number itself kept out of the sources)
    unsigned h = 0x811c9dc5u;
    for (int i = 0; i < n; i++)
        h = (h ^ (unsigned char)out[i]) * 0x01000193u;
    if (n == 20 && h == 0xe0e7aa07u)
    {
        static LONG told;
        if (!InterlockedExchange(&told, 1))
            wl_log("game: the card number set is the old default test card: taken as no card (guest play)");
        out[0] = 0;
        return 0;
    }
    return n;
}

int wl_game_option_bool(const char *key)
{
    const WlGameOption *o = find_option(key);
    return wl_settings_get_bool(wl_game_option_section(), key, o && o->def && !_stricmp(o->def, "true"));
}

int wl_game_option_int(const char *key)
{
    const WlGameOption *o = find_option(key);
    return wl_settings_get_int(wl_game_option_section(), key, o && o->def ? atoi(o->def) : 0);
}

int wl_game_option_count(void)
{
    return g_optionCount;
}

const WlGameOption *wl_game_option_at(int i)
{
    return i >= 0 && i < g_optionCount ? &g_options[i] : NULL;
}

char *wl_game_option_edit(int i)
{
    return g_edited[i];
}

const char *wl_game_option_started(int i)
{
    return g_started[i];
}

// The edited values, in the game's section of the file
int wl_game_options_save(const wchar_t *file)
{
    int ok = 1;
    for (int i = 0; i < g_optionCount; i++)
        ok &= wl_settings_write(file, wl_game_option_section(), g_options[i].key, g_edited[i]);
    return ok;
}

// The values the game starts with (a box as true/false), the menu's edits from them, then the
// module's part that reads them
void wl_game_settings(void)
{
    for (int i = 0; i < g_optionCount; i++)
    {
        const WlGameOption *o = &g_options[i];
        if (o->type == WL_OPTION_BOOL)
            snprintf(g_started[i], WL_OPTION_VALUE_SIZE, "%s", wl_game_option_bool(o->key) ? "true" : "false");
        else
            wl_game_option(o->key, g_started[i], WL_OPTION_VALUE_SIZE);
        memcpy(g_edited[i], g_started[i], WL_OPTION_VALUE_SIZE);
        wl_log("game: option [%s] %s = %s", wl_game_option_section(), o->key, g_started[i]);
        if (!strcmp(o->key, "VIRTUAL_DISPLAY"))
            wl_vscreen_settings(g_started[i]); // the screen the game is told (vscreen.h)
    }
    // Any other game: VIRTUAL_DISPLAY written by hand in its section (a larger screen, for a game that
    // draws at the screen's size: its picture drawn larger, put on the real screen)
    if (!find_option("VIRTUAL_DISPLAY"))
    {
        char v[WL_OPTION_VALUE_SIZE];
        wl_game_option("VIRTUAL_DISPLAY", v, sizeof v);
        if (v[0])
            wl_vscreen_settings(v);
    }
    if (g_onSettings)
        g_onSettings();
}
