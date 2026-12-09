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

// Codemasters' games on Sega Europe cabinets, x86, beside the Sega shell in C:\Sega:
// - GRID (2008, Europa-R), Grid\GRID.exe, Direct3D 9;
// - DiRT Showdown (2015, "Showdown"), Showdown\Showdown.exe, Direct3D 11.
// What they share:
// - They want to live in C:\Sega\<game> with the shell beside it (C:\Sega\shell,
//   C:\Sega\ShellData: settings and calibration): C:\Sega is redirected to the copy's own folder
//   (the parent of the game's), so nothing is written at the root of this PC's disk.
// - The I/O board is the DirectInput "SEGA IO Controller" (their action maps): X steering,
//   Z brake, Rx accelerator, against [CalibrationData] of ShellData.ini; the buttons per game below.
// - The wheel's motor by Out32 of inpout32 (imported statically, pointed at windowsloader by the
//   launcher). GRID's is the Europa-R's port 0x1020, Showdown's the parallel port's 0x378, both
//   coded as Sega Rally 3's: the low nibble 15 - |f| * 14 (0x0F no force), bit 4 the direction.
// - They render at the desktop's size (GRID's hardware_settings_config.xml does not parse: a quote
//   is missing), 3072x1920 on a laptop's panel, too much for a 32-bit game (GRID ran out of memory
//   in races): EnumDisplaySettings tells them windowsloader's [Display] WIDTH x HEIGHT, at most
//   1920x1080 for AUTO.
// - Showdown's audio: its OpenAL takes the Rapture3D driver (rapture3d_oal.dll), which crashes
//   without its settings in the PC's registry (the cabinet's SetupAudioRegistry.bat writes them):
//   the driver is refused, OpenAL takes its generic DirectSound one (wrap_oal.dll).
// - Showdown talks to the Sega shell as Daytona does (segashell.cpp), frames tagged "DSW", an older
//   numbering (+0x194920 names them): it quits when its GAME_MSG_LAUNCHED_OK is not acknowledged.
// - ShellData.ini may say two linked cabinets: the game is told one (ShellData_single.ini's
//   NumCabinets); GRID waits for the other and stops on purpose (+0x1ab9e5).
// - Their link between cabinets (link.h, [Game.<name>] LINK): CabinetID of ShellData.ini from it.
//   GRID's is its "party": 1 hosts, 2 to 6 join (the lower hosts); its cabinets found by a
//   broadcast on UDP 12000 (its LAN discovery, the searcher finding its own session too), then
//   UDP and TCP on 7342; the address it advertises from gethostbyname(its PC's name).

#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "display.h"
#include "ffb.h"
#include "game.h"
#include "hooks.h"
#include "inputs.h"
#include "lang.h"
#include "link.h"
#include "ioports.h"
#include "log.h"
#include "segashell.h"
#include "vdinput.h"
#include "vscreen.h"

enum
{
    IN_STEERING,
    IN_ACCEL,
    IN_BRAKE,
    IN_START,
    IN_VIEW,
    IN_RESET,
    IN_GEARUP,
    IN_GEARDOWN,
    IN_REPLAY,
    IN_PAUSE,
    IN_LOOKBACK,
    IN_BOOST,
    IN_MUSICUP,
    IN_MUSICDOWN,
    IN_COUNT
};

static WlInput g_inputs[IN_COUNT] = {
    {"Steering", "P1_Steer", WL_INPUT_AXIS, 10, 245, 127},
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 30, 200, 30},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 30, 200, 30},
    {"Start", "P1_Start", WL_INPUT_SWITCH, 0, 1, 0},
    {"ViewChange", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"ResetCar", "ResetCar", WL_INPUT_SWITCH, 0, 1, 0},
    {"GearUp", "GearUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"GearDown", "GearDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Replay", "Replay", WL_INPUT_SWITCH, 0, 1, 0},
    {"Pause", "Pause", WL_INPUT_SWITCH, 0, 1, 0},
    {"LookBack", "LookBack", WL_INPUT_SWITCH, 0, 1, 0},
    {"Boost", "Nitro", WL_INPUT_SWITCH, 0, 1, 0},
    {"MusicUp", "MusicUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"MusicDown", "MusicDown", WL_INPUT_SWITCH, 0, 1, 0},
};

struct ButtonMap
{
    int input, button;
};

// ActionMap\actionMapSEGAController.xml: 0 Start (menus: select), 1 view, 2 reset the car,
// 3 / 4 gear up / down, 6 instant replay, 7 pause, 9 look back
static const ButtonMap g_gridButtons[] = {
    {IN_START, 0}, {IN_VIEW, 1}, {IN_RESET, 2}, {IN_GEARUP, 3}, {IN_GEARDOWN, 4}, {IN_REPLAY, 6}, {IN_PAUSE, 7}, {IN_LOOKBACK, 9}, {-1, 0},
};

// win\actionmap\sega_controller.xml: 0 Start, 1 view, 2 boost, 3 / 4 music up / down, 5 reset
static const ButtonMap g_showdownButtons[] = {
    {IN_START, 0}, {IN_VIEW, 1}, {IN_BOOST, 2}, {IN_MUSICUP, 3}, {IN_MUSICDOWN, 4}, {IN_RESET, 5}, {-1, 0},
};

static const ButtonMap *g_buttons;

static unsigned short axis_of(int raw)
{
    if (raw < 0)
        raw = 0;
    if (raw > 255)
        raw = 255;
    return (unsigned short)(raw * 257);
}

static void fill_board(unsigned short axes[WL_VDINPUT_AXES], unsigned char *buttons)
{
    axes[0] = axis_of(wl_input_get(&g_inputs[IN_STEERING]));
    axes[2] = axis_of(wl_input_get(&g_inputs[IN_BRAKE]));
    axes[3] = axis_of(wl_input_get(&g_inputs[IN_ACCEL]));
    for (const ButtonMap *b = g_buttons; b->input >= 0; b++)
        buttons[b->button] = wl_input_get(&g_inputs[b->input]) != 0;
}

static const WlVirtualJoystick g_board = {
    "SEGA IO Controller",
    0x0CA3,
    0x0001,
    12,
    fill_board,
};

// The motor's port back to the force -1..1, > 0 pushing left
static unsigned short g_ffbPort; // GRID 0x1020 (the Europa-R's), Showdown 0x378 (the parallel port's)

// [Game.showdown] FFB_DAMPER: a damper the wheel plays by itself, against its own speed. Showdown's
// force is a stiff centring spring and a term of the wheel's speed (+0xd2e000), made for a cabinet's
// wheel, heavy and slow: a quick wheel, the force reaching it a few milliseconds late, swings
// from side to side by itself (a wave of 3 to 12 Hz, up to 10 of 15 levels). The damper, played
// at once by the wheel, takes that swing away
static void damper_apply(const char *value)
{
    int percent = value ? atoi(value) : 0;
    percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    static int was = -1;
    if (percent != was)
        wl_log("codemasters: the wheel's damper %d%%", percent);
    was = percent;
    wl_ffb_set_conditions(0, 0, 0, percent / 100.0);
}

// [Game.showdown] FFB_STRENGTH: the game's force scaled (percent), for its own spring the stiffer
// the stronger: the wheel's own motor, much stronger for its wheel than a cabinet's, swung it
static volatile LONG g_strength = 100;

static void strength_apply(const char *value)
{
    int percent = value && *value ? atoi(value) : 100;
    percent = percent < 0 ? 0 : percent > 200 ? 200 : percent;
    if (percent != (int)g_strength)
        wl_log("codemasters: the game's force at %d%%", percent);
    InterlockedExchange(&g_strength, percent);
}

// The game's last force and when it wrote it: a game that stops writing (Showdown while it loads a
// race, its thread busy for seconds) leaves its last force held, the wheel pushed to its end stop;
// after 300 ms without a byte the force is let go, until the next
static volatile LONG g_lastWrite;
static volatile LONG g_holding;

static DWORD WINAPI stale_thread(LPVOID)
{
    int told = 0;
    for (;;)
    {
        Sleep(50);
        DWORD since = GetTickCount() - (DWORD)g_lastWrite;
        if (g_lastWrite && since > 300 && InterlockedExchange(&g_holding, 0))
        {
            wl_ffb_set(0);
            if (told++ < 50)
                wl_log("codemasters: no motor byte for %lu ms: the force let go", since);
        }
    }
}

static void port_write(unsigned short port, unsigned short value)
{
    if (port != g_ffbPort)
        return;
    InterlockedExchange(&g_lastWrite, (LONG)GetTickCount());
    // The bytes as the game writes them, each change (the first 60): what it sends at rest and as
    // a race starts
    static unsigned short was = 0xFFFF;
    static int told;
    if (value != was && told < 60)
    {
        told++;
        wl_log("codemasters: motor 0x%02x", value);
    }
    was = value;
    // Showdown's byte (+0xd2dd80; GRID's alike): its force f (-1..1, > 0 pushing left) times its
    // strength, bit 4 clear and the nibble 15 - trunc(14 |f|) for f >= 0 (15 none, 1 the
    // strongest), bit 4 set and 15 - trunc(15 |f|) for f < 0 (15 none, 0 the strongest)
    int nibble = value & 0x0F;
    double f = (value & 0x10) ? -(15 - nibble) / 15.0 : nibble ? (15 - nibble) / 14.0 : 0;
    f *= g_strength / 100.0;
    InterlockedExchange(&g_holding, f != 0);
    wl_ffb_set(f);
}

// [Network] of ShellData.ini: alone, cabinet 1 of 1; linked (link.h), LINK's count and CABINET
static int ini_override(const char *file, const char *section, const char *key, char *value, size_t size)
{
    size_t n = strlen(file);
    if (n < 13 || _stricmp(file + n - 13, "ShellData.ini") || _stricmp(section, "Network"))
        return 0;
    if (!_stricmp(key, "NumCabinets"))
        snprintf(value, size, "%d", wl_link_count() ? wl_link_count() : 1);
    else if (!_stricmp(key, "CabinetID") && wl_link_count())
        snprintf(value, size, "%d", wl_link_cabinet());
    else
        return 0;
    return 1;
}

// Showdown's link between cabinets (link.h): its "linked_group_mode", the sessions it finds on
// its network

static void showdown_settings(void)
{
    wl_link_settings(GetModuleHandleW(NULL));
    char v[16];
    wl_game_option("FFB_DAMPER", v, sizeof v);
    damper_apply(v);
    wl_game_option("FFB_STRENGTH", v, sizeof v);
    strength_apply(v);
}

// GRID's: cabinets 1 to 6

// GRID linked: its LAN discovery server (its port 12001, +0x66ca40) answers a cabinet's search only
// when every field read matches its own; the searches say territory 0 and track pack 0, its server
// holds 0xFFFFFFFF for both (ShellData.ini's Territory and TrackPack empty): no search was answered
// between two cabinets. The server's are made the searches' (0), the reply then
// carrying what its searcher expects. Its reads traced (its server's, its searcher's of the answers,
// +0x66c680): each value read and whether the read held, and the server's values once
static int(__fastcall *oGridReadU32)(void *reader, void *edx, DWORD *value);
static int(__fastcall *oGridReadBool)(void *reader, void *edx, unsigned char *value);
static int(__fastcall *oGridServerPoll)(void *server, void *edx, int arg);

static const char *grid_reader(const void *caller)
{
    ULONG_PTR at = (ULONG_PTR)caller;
    return at >= 0xA6CA40 && at < 0xA6CC27 ? "server" : at >= 0xA6C680 && at < 0xA6C990 ? "searcher" : NULL;
}

static int __fastcall grid_read_u32(void *reader, void *edx, DWORD *value)
{
    const void *caller = WL_CALLER;
    int r = oGridReadU32(reader, edx, value);
    static volatile LONG logged;
    const char *who = grid_reader(caller);
    char where[64];
    if (who && InterlockedIncrement(&logged) <= 200)
        wl_log("link: GRID's discovery %s read a number at %s: %s, 0x%08lX (its reader's checks %d, error %d)", who, wl_where(caller, where, sizeof where),
               (r & 0xFF) ? "held" : "failed", value ? *value : 0, ((unsigned char *)reader)[0x1D], ((unsigned char *)reader)[0x1C]);
    return r;
}

static int __fastcall grid_read_bool(void *reader, void *edx, unsigned char *value)
{
    const void *caller = WL_CALLER;
    int r = oGridReadBool(reader, edx, value);
    static volatile LONG logged;
    const char *who = grid_reader(caller);
    char where[64];
    if (who && InterlockedIncrement(&logged) <= 60)
        wl_log("link: GRID's discovery %s read a flag at %s: %s, %u (its reader's checks %d, error %d)", who, wl_where(caller, where, sizeof where),
               (r & 0xFF) ? "held" : "failed", value ? *value : 0, ((unsigned char *)reader)[0x1D], ((unsigned char *)reader)[0x1C]);
    return r;
}

static int __fastcall grid_server_poll(void *server, void *edx, int arg)
{
    DWORD *s = (DWORD *)server;
    if (s[2] == 1 && s[5] && (s[8] == 0xFFFFFFFF || s[9] == 0xFFFFFFFF))
    {
        static volatile LONG logged;
        if (InterlockedIncrement(&logged) <= 10)
            wl_log("link: GRID's discovery server %p on: title 0x%08lX, version 0x%08lX, territory 0x%08lX, track pack 0x%08lX, flag %u; "
                   "0xFFFFFFFF (none) made 0, as its searches say",
                   server, s[6], s[7], s[8], s[9], ((const unsigned char *)server)[0x28]);
        if (s[8] == 0xFFFFFFFF)
            s[8] = 0;
        if (s[9] == 0xFFFFFFFF)
            s[9] = 0;
    }
    return oGridServerPoll(server, edx, arg);
}

static void grid_trace(void)
{
    static const unsigned char u32Was[6] = {0x51, 0x56, 0x6A, 0x06, 0x8B, 0xF1}, boolWas[6] = {0x51, 0x56, 0x6A, 0x01, 0x8B, 0xF1},
                               pollWas[6] = {0x81, 0xEC, 0x40, 0x04, 0x00, 0x00};
    if (!memcmp((void *)0x740700, u32Was, 6))
        wl_hook_code((void *)0x740700, (void *)grid_read_u32, (void **)&oGridReadU32, "its stream's number reads (+0x340700), the LAN discovery's traced");
    if (!memcmp((void *)0x73F700, boolWas, 6))
        wl_hook_code((void *)0x73F700, (void *)grid_read_bool, (void **)&oGridReadBool, "its stream's flag reads (+0x33f700), the LAN discovery's traced");
    if (!memcmp((void *)0xA6CA40, pollWas, 6))
        wl_hook_code((void *)0xA6CA40, (void *)grid_server_poll, (void **)&oGridServerPoll, "its LAN discovery server's poll (+0x66ca40)");
}

static void grid_settings(void)
{
    if (wl_link_settings(GetModuleHandleW(NULL)))
        grid_trace();
}

// Showdown's shell commands (+0x194920)
static const char *const g_showdownMsgs[] = {
    "GAME_MSG_NOP", "GAME_MSG_ACK", "UNDEFINED", "GAME_MSG_LAUNCHED_OK", "GAME_MSG_ASSETS_LOADED", "GAME_MSG_CREDITUSED",
    "GAME_MSG_GAMESTART", "GAME_MSG_GAMEEND", "GAME_MSG_GAMECONTINUE", "GAME_MSG_SECURITY_CHALLENGE", "GAME_MSG_EVENT",
    "GAME_MSG_STATE", "GAME_MSG_GAMESHUTDOWN", "SHELL_MSG_SETCREDIT", "SHELL_MSG_SECURITY_AUTHENTICATE", "SHELL_MSG_EXIT",
    "SHELL_MSG_SET_SKU", "SHELL_MSG_KEYPAD_PRESSED", "GAME_MSG_BONUS_CODE", "SHELL_MSG_BONUS_CODE_VALID", "SHELL_MSG_BONUS_CODE_INVALID",
    "GAME_MSG_BIT_CODE", "SHELL_MSG_BONUS_CODE", "UNDEFINED", "SHELL_MSG_MOTIONBASE_ENABLED", "SHELL_MSG_QRCODE_READY",
    "SHELL_MSG_SPOOF_BUTTON", "GAME_MSG_KEYBOARD_SPOOF",
};

static WlSegaShell g_shell = {
    "DSW", g_showdownMsgs, (int)(sizeof g_showdownMsgs / sizeof g_showdownMsgs[0]), 0x09, 0x0e, 0x0d, 0x10, 0x05, 0x03, 0x01, 1, NULL, NULL, 1,
};

// The desktop's size the game renders at
static BOOL(WINAPI *oEnumDisplaySettingsA)(LPCSTR, DWORD, DEVMODEA *);
static BOOL WINAPI hEnumDisplaySettingsA(LPCSTR device, DWORD mode, DEVMODEA *dm)
{
    BOOL ok;
    if (wl_vscreen_display_settings_a(device, mode, dm, WL_CALLER, oEnumDisplaySettingsA, &ok)) // VIRTUAL_DISPLAY's (vscreen.h)
        return ok;
    ok = oEnumDisplaySettingsA(device, mode, dm);
    if (!ok || wl_busy() || mode != ENUM_CURRENT_SETTINGS || !dm)
        return ok;
    int w, h;
    wl_display_internal(&w, &h);
    if (!w || !h)
    {
        w = dm->dmPelsWidth > 1920 ? 1920 : (int)dm->dmPelsWidth;
        h = dm->dmPelsHeight > 1080 ? 1080 : (int)dm->dmPelsHeight;
    }
    static int logged;
    if (!logged++)
        wl_log("display: the desktop given to the game as %dx%d (it is %lux%lu)", w, h, dm->dmPelsWidth, dm->dmPelsHeight);
    dm->dmPelsWidth = (DWORD)w;
    dm->dmPelsHeight = (DWORD)h;
    return ok;
}

static WlHook g_hooks[] = {
    WL_HOOK(L"user32.dll", EnumDisplaySettingsA),
};

// The ranges follow the cabinet's calibration ([CalibrationData] of ShellData.ini)
static void read_calibration(const char *sega)
{
    char ini[MAX_PATH];
    snprintf(ini, MAX_PATH, "%s\\ShellData\\ShellData.ini", sega);
    struct
    {
        int input;
        const char *low, *high;
    } cal[] = {
        {IN_STEERING, "SteeringLeft", "SteeringRight"},
        {IN_ACCEL, "AccelUp", "AccelDown"},
        {IN_BRAKE, "BrakeUp", "BrakeDown"},
    };
    for (int i = 0; i < 3; i++)
    {
        WlInput *in = &g_inputs[cal[i].input];
        in->rawLow = GetPrivateProfileIntA("CalibrationData", cal[i].low, in->rawLow, ini);
        in->rawHigh = GetPrivateProfileIntA("CalibrationData", cal[i].high, in->rawHigh, ini);
        in->rawRest = in->type == WL_INPUT_AXIS ? (in->rawLow + in->rawHigh + 1) / 2 : in->rawLow;
        wl_log("  %s: %d..%d, rest %d", in->name, in->rawLow, in->rawHigh, in->rawRest);
    }
}

// GRID and DiRT Showdown share the table. A button the game's action map does not read is dropped.
static void codemasters_inputs(void)
{
    int used[IN_COUNT];
    memset(used, 0, sizeof used);
    used[IN_STEERING] = used[IN_ACCEL] = used[IN_BRAKE] = 1;
    for (const ButtonMap *b = g_buttons; b->input >= 0; b++)
        if (b->input < IN_COUNT)
            used[b->input] = 1;
    for (int i = 0; i < IN_COUNT; i++)
        if (!used[i])
            g_inputs[i].action = NULL;
}

int wl_game_codemasters(const wchar_t *exePath, const char **name, const char **title)
{
    const wchar_t *base = wcsrchr(exePath, L'\\');
    base = base ? base + 1 : exePath;
    int grid = !_wcsicmp(base, L"GRID.exe"), showdown = !_wcsicmp(base, L"Showdown.exe");
    if (!grid && !showdown)
        return 0;
    *name = grid ? "grid" : "showdown";
    *title = grid ? "GRID" : "DiRT Showdown";
    g_buttons = grid ? g_gridButtons : g_showdownButtons;
    g_ffbPort = grid ? 0x1020 : 0x378;
    wl_log("game: %s", *title);
    wl_game_set_boards("Controls on DirectInput board \"SEGA IO Controller\"",
                       grid ? "Motor board: Sega PC parallel-port driver (I/O port 0x1020 through inpout32: strength nibble, direction bit)"
                            : "Motor board: Sega PC parallel-port driver (port 0x378 through inpout32: strength nibble, direction bit)");

    // The copy's C:\Sega: the parent of the game's folder
    char sega[MAX_PATH];
    WideCharToMultiByte(CP_ACP, 0, exePath, (int)(base - exePath), sega, MAX_PATH, NULL, NULL);
    sega[base - exePath] = 0;
    char *end = sega + strlen(sega);
    if (end > sega && end[-1] == '\\')
        *--end = 0;
    char *parent = strrchr(sega, '\\');
    if (parent)
        *parent = 0;
    wl_files_redirect("C:\\Sega", sega);

    read_calibration(sega);
    codemasters_inputs();
    wl_inputs_set_table(g_inputs, IN_COUNT);
    wl_vdinput_register(&g_board);
    wl_ioports_set_writer(port_write);
    HANDLE stale = CreateThread(NULL, 0, stale_thread, NULL, 0, NULL);
    if (stale)
        CloseHandle(stale);
    wl_files_set_ini_override(ini_override);
    wl_display_set_internal_supported(1);
    wl_hooks_add(g_hooks, sizeof g_hooks / sizeof g_hooks[0]);
    wl_vscreen_hooked_elsewhere_a(); // its hook answers VIRTUAL_DISPLAY too

    if (showdown)
    {
        wl_system_refuse_dll("rapture3d_oal.dll");
        char ini[MAX_PATH];
        snprintf(ini, MAX_PATH, "%s\\ShellData\\ShellData.ini", sega);
        g_shell.freeplay = GetPrivateProfileIntA("Credit", "Freeplay", 1, ini) != 0;
        wl_segashell_start(&g_shell);
        wl_game_use_options("showdown");
        wl_game_option_hooks("FFB_DAMPER", damper_apply, NULL);
        wl_game_option_hooks("FFB_STRENGTH", strength_apply, NULL);
        wl_game_on_settings(showdown_settings);
    }
    if (grid)
    {
        // From OpenParrot (Functions/Games/Europa-R/GRID.cpp, GPL v3), the same executable: once the
        // front end is up the game stops on purpose (a write to address 0) when a check fails on
        // this PC; the write is taken out
        static const unsigned char crash[] = {0x89, 0x00}, nop2[] = {0x90, 0x90};
        wl_patch_code((void *)0x5AB9E5, crash, nop2, 2, "the deliberate stop");
        wl_game_use_options("grid");
        wl_game_on_settings(grid_settings);
    }
    return 1;
}
