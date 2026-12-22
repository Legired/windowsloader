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

// Raw Thrills PC: the games of sdaemon.exe (x86), each told by its program's CRC-32 (every game's
// program has that name, its time stamp may change). Reimplemented from windowsarcadeloader's
// findings (aderumier, GPL v3, https://github.com/aderumier/windowsarcadeloader, crates/
// payload-rawthrills/src: sdaemon.rs, common.rs, h2o.rs, sb2.rs, dd.rs, cars.rs, batman.rs,
// rio.rs, nicktoons_3dnow.rs): each game's places, its board, what it needs. Batman's wheel force
// as found by FFBArcadePlugin (Boomslangnz, GPL v3, Game Files/Batman.cpp). Six families:
//
// - The JAMMA USB board read by the game itself (Direct3D 8): The Fast and the Furious (2004,
//   built 2006), its Drift (2007, built 2010), Super Bikes (2006, built 2010), Nicktoons Nitro
//   Racing (2009). The game reads its board in an I/O thread: each 4-byte report goes to its
//   parser, which keeps a held flag and a pressed-once latch per input and the analog bytes.
//   Reports (byte 0 = 4, byte 1 the kind):
//   - 0x80: byte 2 switches, active low (0x01 coin 1, 0x02 start, 0x04 coin 2, 0x08 brake or
//     handbrake, 0x10 service, 0x20 test, 0x80 bill); byte 3 active low (0x04 volume up, 0x08 down)
//   - 0xA0: byte 2 the accelerator, byte 3 the brake (1 released: the test menu's calibration
//     takes the smallest value but 0 as the minimum)
//   - 0xE0: byte 2 the DIP switches, active low (0x80 the link, 0x07 the cabinet - 1), byte 3 1
//   - 0xC0 + the keypad's key (0xF none): byte 2 the wheel (0x80 centred), byte 3 active low
//     (0x01 view, 0x02 button 2, 0x04 button 3, 0x08 tunes), active high its gear switches
//     0x10..0x80
//   The board is not opened: its init is replaced by a thread of windowsloader's handing the parser the
//   reports every 4 ms; the per-frame check of the board's status always finds it working. The
//   game's keyboard controls (developer keys) are turned off, the board's only. The base path of
//   its files (prefixed in fixed buffers) left empty: its names relative to the current
//   directory. The force (a byte to the motor by the parallel port): its function replaced, the
//   force played. Nicktoons also checks its board object and its HASP key's feature, both
//   answered; its vector maths in AMD 3DNow!, absent from today's processors, are translated to
//   SSE2 (each block checked byte for byte first).
// - H2Overdrive (2009, the 2010 "Triton" build, Direct3D 9): the same board as an object of the
//   game: its Open answered, its per-frame poll and its status block made of windowsloader's reports. Service
//   and test also come through the game's press detector (its keyboard poller is off in this
//   build), the keys it reads with GetAsyncKeyState answered. Its PortTalk driver ("\\.\PortTalk",
//   absent) answered. The wheel's force and its spring read from the game.
// - SetControl (The Fast and the Furious SuperCars, 2010, the 2014 build, Direct3D 8): the game's
//   inputs behind its SetControl(code, value), called by a thread of windowsloader's: switches 0x10000 + n,
//   the analog values 0x10020..0x10022 (0..4095), the gear lever 0x10005..0x10008, the keypad
//   0x10080..0x1008b. Its board's init removed, the board present, its messages dropped.
//   Winter X Games SnoCross (2022 build 1.58, Direct3D 8) the same way on its own path without
//   a board, its protection's traps and its board missing reboot undone.
// - Super Bikes 2 (2010, Direct3D 8): the board's inputs in the game's keyboard table (a byte per
//   code: bit 0 held, bit 1 pressed once) and its analog table (a dword per code, 0..255), written
//   by windowsloader's poll in place of the game's.
// - Dirty Drivin' (2011, build 1.14, Direct3D 9): without its cabinet's hardware the game drives
//   the truck from its developer keyboard: its steering and throttle floats are windowsloader's, START and
//   the crank its Space, VIEW its V; the coins by the coin board's callback, test, service and
//   the volume by its switches' latches. Its cabinet has no brake pedal: the brake its physics
//   know, which only a developer's gamepad gives, is windowsloader's.
// - The RIO board behind libusb0 (Cars, 2012, its 4 GB build, Direct3D 9; Batman, 2013,
//   Direct3D 11): one bus with the RIO (VID 0C70, PID 0780), every call succeeding, each read a
//   type 2 packet made of windowsloader's inputs (the switches as 4-bit change counters, the analog values on
//   12 bits). Cars' HASP key (its API linked in the program) answered; Batman's cabinet check.
//
// The cabinet's keypad (12 keys: 1-9, *, 0, #) is the PC's numeric keypad: . or * for *, + or
// Enter for #. D:\ (the audits, settings, calibration, best times) is the game's folder.

#include <windows.h>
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
#include "outputs.h"
#include "link.h"
#include "rawthrills_ffb.h"
#include "log.h"
#include "rtprofiles.h"
#include "settings.h"
#include "vdev.h"
#include "vscreen.h"
#include "wlshared.h"

#if defined(_M_IX86)

// ------------------------------------------------------------------------------
// The places in the program
// ------------------------------------------------------------------------------

struct Site
{
    unsigned va; // the program's address
    unsigned char bytes[16];
    int length;
};

// A site and what replaces its first bytes
struct Fix
{
    Site site;
    unsigned char code[8];
    int length;
};

static const char *g_title;
static unsigned char *g_exe;
static unsigned g_base = 0x400000; // the program's own base (Batman's 0x12D0000)

static unsigned char *at(unsigned va)
{
    return g_exe + (va - g_base);
}

static int site_ok(const Site *s)
{
    return !s->va || !memcmp(at(s->va), s->bytes, s->length);
}

static int sites_ok(const Site *const *sites, int count)
{
    for (int i = 0; i < count; i++)
        if (!site_ok(sites[i]))
        {
            wl_log("rawthrills: %s: unexpected code at 0x%x, not the build this was made for: left alone", g_title, sites[i]->va);
            return 0;
        }
    return 1;
}

// Written over what is there now (its site checked before)
static int put(unsigned va, const void *bytes, int length, const char *what)
{
    char name[160];
    snprintf(name, sizeof name, "%s's %s", g_title, what);
    return wl_patch_code(at(va), at(va), bytes, length, name);
}

// The function at va replaced: mov eax, target; jmp eax
static int redirect(unsigned va, const void *target, const char *what)
{
    unsigned char code[7] = {0xB8, 0, 0, 0, 0, 0xFF, 0xE0};
    *(unsigned *)(code + 1) = (unsigned)(size_t)target;
    return put(va, code, 7, what);
}

static int apply_fixes(const Fix *fixes, int count, const char *what)
{
    for (int i = 0; i < count; i++)
        if (!site_ok(&fixes[i].site))
        {
            wl_log("rawthrills: %s: unexpected code at 0x%x, not the build this was made for: left alone", g_title, fixes[i].site.va);
            return 0;
        }
    for (int i = 0; i < count; i++)
        put(fixes[i].site.va, fixes[i].code, fixes[i].length, what);
    return 1;
}

static const unsigned char NOPS[12] = {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
static const unsigned char RET0[3] = {0x33, 0xC0, 0xC3};             // xor eax, eax; ret
static const unsigned char RET1[6] = {0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3}; // mov eax, 1; ret

// ------------------------------------------------------------------------------
// Shared: the keypad, the force
// ------------------------------------------------------------------------------

static const unsigned char KEYPAD_NONE = 0x0F;

// The keypad's key (1-9, *, 0, #: 0..11) from the PC's numeric keypad, 0xF none
static unsigned char keypad_key(void)
{
    // the Aime card's PIN (rtprofiles.cpp) first
    char typed = wl_rtprofiles_key();
    if (typed)
        return (unsigned char)(typed == '*' ? 9 : typed == '#' ? 11 : typed == '0' ? 10 : typed - '1');
    static const int keys[12][2] = {{VK_NUMPAD1, 0}, {VK_NUMPAD2, 0}, {VK_NUMPAD3, 0}, {VK_NUMPAD4, 0}, {VK_NUMPAD5, 0}, {VK_NUMPAD6, 0},
                                    {VK_NUMPAD7, 0}, {VK_NUMPAD8, 0}, {VK_NUMPAD9, 0}, {VK_DECIMAL, VK_MULTIPLY}, {VK_NUMPAD0, 0},
                                    {VK_ADD, VK_RETURN}};
    for (int i = 0; i < 12; i++)
        for (int k = 0; k < 2 && keys[i][k]; k++)
            if (GetAsyncKeyState(keys[i][k]) & 0x8000)
                return (unsigned char)i;
    return KEYPAD_NONE;
}

// The game's force (-1..1, > 0 pushing left), played when it changes
static void force(double f)
{
    static double last = 0;
    if (f != f)
        f = 0;
    f = f < -1 ? -1 : f > 1 ? 1 : f;
    if (f != last)
    {
        static int told;
        if (f != 0 && told++ < 5)
            wl_log("rawthrills: %s: the wheel's force %.3f (> 0 to the left)", g_title, f);
        last = f;
        // the physics force feedback on: played by its thread, with its effects
        if (!wl_rtffb_game_force(f))
            wl_ffb_set(f);
    }
}

static int held(WlInput *inputs, int i)
{
    return wl_input_get(&inputs[i]) != 0;
}

// A float of the game, 0 when it cannot be read (its objects not made yet)
static float read_float(unsigned va)
{
    __try
    {
        float f = *(volatile float *)(size_t)va;
        return f == f ? f : 0.0f;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return 0.0f;
    }
}

static unsigned read_u32(unsigned va)
{
    __try
    {
        return *(volatile unsigned *)(size_t)va;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

// ------------------------------------------------------------------------------
// The JAMMA USB board, read by the game (The Fast and the Furious, Drift, Super Bikes, Nicktoons)
// ------------------------------------------------------------------------------

enum
{
    RT_STEERING,
    RT_GAS,
    RT_BRAKE,
    RT_COIN,
    RT_START,
    RT_SERVICE,
    RT_TEST,
    RT_HANDBRAKE, // the brake switch (Super Bikes' brake, The Fast and the Furious' handbrake)
    RT_VIEW,
    RT_TUNES,
    RT_GEARUP,
    RT_GEARDOWN,
    RT_VOLUP,
    RT_VOLDOWN,
    RT_BUTTON2, // the panel's buttons 2 and 3 (Drift's switch test "2", "3"; its menus' navigation)
    RT_BUTTON3,
    RT_CARD, // the Aime card (rtprofiles.cpp)
    RT_COUNT,
    // The Fast and the Furious and its Drift only (g_carInputs): the 4 position lever set at once
    RT_GEAR1 = RT_COUNT,
    RT_GEAR2,
    RT_GEAR3,
    RT_GEAR4,
    RT_CAR_COUNT
};

static WlInput g_inputs[RT_COUNT] = {
    {"Steering", "P1_Steer", WL_INPUT_AXIS, 0, 255, 128},
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 1, 255, 1},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 1, 255, 1},
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0},
    {"Start", "P1_Start", WL_INPUT_SWITCH, 0, 1, 0},
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},
    {"Handbrake", "Handbrake", WL_INPUT_SWITCH, 0, 1, 0},
    {"View", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"Tunes", "MusicUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"GearUp", "GearUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"GearDown", "GearDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeUp", "VolumeUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeDown", "VolumeDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Button2", "View2", WL_INPUT_SWITCH, 0, 1, 0},
    {"Button3", "View3", WL_INPUT_SWITCH, 0, 1, 0},
    {"Card", "P1_Card", WL_INPUT_SWITCH, 0, 1, 0},
};

// The Fast and the Furious and its Drift: g_inputs (copied at the start, car_inputs), their panel's
// view buttons View1 to View3 (the switch test's names), then the lever's 4 positions held (an H
// shifter); GearUp and GearDown still step it
static WlInput g_carInputs[RT_CAR_COUNT];
static const WlInput g_gearInputs[] = {
    {"Gear1", "Gear1", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear2", "Gear2", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear3", "Gear3", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear4", "Gear4", WL_INPUT_SWITCH, 0, 1, 0},
};
static_assert(sizeof g_gearInputs / sizeof g_gearInputs[0] == RT_CAR_COUNT - RT_COUNT, "a gear's input for each RT_GEAR*");

static void car_inputs(void)
{
    memcpy(g_carInputs, g_inputs, sizeof g_inputs);
    g_carInputs[RT_VIEW].name = "View1";
    memcpy(g_carInputs + RT_COUNT, g_gearInputs, sizeof g_gearInputs);
}

// Nicktoons, a kart: no handbrake, no gears, no tunes
static WlInput g_kartInputs[] = {
    {"Steering", "P1_Steer", WL_INPUT_AXIS, 0, 255, 128},
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 1, 255, 1},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 1, 255, 1},
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0},
    {"Start", "P1_Start", WL_INPUT_SWITCH, 0, 1, 0},
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},
    {"View", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeUp", "VolumeUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeDown", "VolumeDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Card", "P1_Card", WL_INPUT_SWITCH, 0, 1, 0},
};

enum
{
    IO_WRITE, // an instruction writing the flags: removed
    IO_STORE, // an instruction storing them in var: removed, var the board's
    IO_IMM    // mov dword [var], imm32: its immediate the board's
};

enum
{
    GEARS_SEQUENTIAL, // SHIFT up, the developer key Down made input 0x1006 (Super Bikes)
    GEARS_LEVER,      // a 4 position lever, kept here from up and down
    GEARS_NONE        // a kart
};

struct RtGame
{
    Site boardInit, parser, boardCheck, basePath, keyboardHeld, keyboardOnce;
    int ioKind;
    Site io;
    unsigned ioVar;
    int gears;
    Site shiftDownKey; // GEARS_SEQUENTIAL
    unsigned gameState;
    int brakePedalSwitch; // the brake pedal also presses the brake switch
    Site ffb;             // va 0: none
};

static const RtGame g_superbikes = {
    {0x4c47b0, {0x51, 0xe8, 0x1a, 0x58, 0x00, 0x00, 0x85, 0xc0}, 8},
    {0x4c4900, {0x53, 0x55, 0x56, 0x8b, 0x74, 0x24, 0x10}, 7},
    {0x4b7949, {0x74, 0x04, 0x0b, 0xc8}, 4},
    {0x4b37a0, {0x8b, 0x44, 0x24, 0x04, 0x57, 0x85, 0xc0}, 7},
    {0x4b8006, {0x81, 0xf9, 0xff, 0x00, 0x00, 0x00}, 6},
    {0x4b81df, {0x8a, 0x91, 0xc8, 0x43, 0x59, 0x03}, 6},
    IO_WRITE, {0x44aaf6, {0x36, 0xc7, 0x05, 0x04, 0x45, 0x55, 0x00, 0x00, 0x07, 0x00, 0x00}, 11}, 0,
    GEARS_SEQUENTIAL, {0x45c650, {0x68, 0xd0, 0x00, 0x00, 0x00}, 5}, 0x57eb88,
    1, {0}};

static const RtGame g_fnf = {
    {0x486800, {0x51, 0xe8, 0x8a, 0x8e, 0x01, 0x00, 0x85, 0xc0}, 8},
    {0x486950, {0x53, 0x55, 0x57, 0x8b, 0x7c, 0x24, 0x10}, 7},
    {0x4834b9, {0x74, 0x04, 0x0b, 0xc8}, 4},
    {0x4769e0, {0x8b, 0x44, 0x24, 0x04, 0x57, 0x85, 0xc0}, 7},
    {0x483b76, {0x81, 0xf9, 0xff, 0x00, 0x00, 0x00}, 6},
    {0x483d4f, {0x8a, 0x91, 0x88, 0x69, 0x5b, 0x03}, 6},
    IO_STORE, {0x440240, {0x89, 0x35, 0x94, 0x59, 0x53, 0x00}, 6}, 0x535994,
    GEARS_LEVER, {0}, 0,
    0, {0x46de10, {0xa1, 0xd4, 0x2e, 0x5b, 0x00, 0x85, 0xc0, 0x75, 0x03}, 9}};

static const RtGame g_drift = {
    {0x4d9db0, {0xc3, 0xe8, 0x4a, 0x65, 0x00, 0x00, 0x85, 0xc0}, 8}, // the copy returns at once
    {0x4d9f00, {0x53, 0x55, 0x56, 0x8b, 0x74, 0x24, 0x10}, 7},
    {0x4ccfc9, {0x74, 0x04, 0x0b, 0xc8}, 4},
    {0x4c7c60, {0x8b, 0x44, 0x24, 0x04, 0x57, 0x85, 0xc0}, 7},
    {0x4cd686, {0x81, 0xf9, 0xff, 0x00, 0x00, 0x00}, 6},
    {0x4cd85f, {0x8a, 0x91, 0x20, 0x59, 0x5b, 0x04}, 6},
    IO_IMM, {0x4553f6, {0xc7, 0x05, 0x1c, 0xfc, 0x56, 0x00, 0x00, 0x1f, 0x00, 0x00}, 10}, 0,
    GEARS_LEVER, {0}, 0,
    1, {0x48a830, {0xa1, 0xa4, 0x3c, 0x5a, 0x00, 0x85, 0xc0, 0x75, 0x03}, 9}};

static const RtGame g_nicktoons = {
    {0x4a0cc0, {0x51, 0xe8, 0x5a, 0xa0, 0x00, 0x00, 0x85, 0xc0}, 8},
    {0x4a0e10, {0x53, 0x55, 0x56, 0x8b, 0x74, 0x24, 0x10}, 7},
    {0x494d79, {0x74, 0x04, 0x0b, 0xc8}, 4},
    {0x491a40, {0x8b, 0x44, 0x24, 0x04, 0x57, 0x85, 0xc0}, 7},
    {0x49541c, {0x81, 0xf9, 0xff, 0x00, 0x00, 0x00}, 6},
    {0x49560c, {0x8a, 0x91, 0x70, 0xc7, 0xe4, 0x01}, 6},
    IO_IMM, {0x444456, {0xc7, 0x05, 0x14, 0xda, 0x5e, 0x00, 0x00, 0x10, 0x00, 0x00}, 10}, 0,
    GEARS_NONE, {0}, 0,
    0, {0x485010, {0xa1, 0xc8, 0x57, 0x64, 0x00, 0x85, 0xc0, 0x75, 0x03}, 9}};

// Nicktoons: its board object, read at boot and every frame (its lamps and watchdog sent to it),
// and its cabinet's feature check (without the HASP key, its SDK waits on the network licence
// manager)
static const Site NT_BOARD_SEND = {0x4aabd0, {0x56, 0x8b, 0x74, 0x24, 0x08, 0x33, 0xc9}, 7};
static const Site NT_FEATURE_CHECK = {0x44a8e0, {0x51, 0xa1, 0x88, 0xef, 0x5b, 0x00}, 6};
static const unsigned NT_BOARD_STATE = 0x1e57b08;

static const RtGame *g_jamma;
static WlInput *g_jammaInputs;

static int g_lever = -1, g_leverUp, g_leverDown; // the lever kept here, 0 = 1st, -1 neutral (at the start)
static int g_leverH; // a gear of Gear1..Gear4 held at the last report (an H shifter): neutral once released

static const unsigned char LEVER_4[4] = {0x10, 0x20, 0x40, 0x80};

// [Game.<name>] FIRST_GEAR (the controls page): the lever put in 1st at the game's start and at each
// race's, for a player without an H shifter; off, in neutral at the start as the cabinet's
static volatile int g_firstGear;
static volatile LONG g_leverStart; // FIRST_GEAR read on at the start (rt_settings): the 1st asked once
static unsigned rt_screen(void);   // the game's screen (rt_records'), 0 when not known

// The lever to be put in 1st now: FIRST_GEAR on, and the game's start (the settings read after the
// loop's first calls, SuperCars' thread started with the board) or a race begun since the last call
// (the game's screen 0xB or 0xC)
static int rt_lever_first(int *inRace)
{
    unsigned screen = rt_screen();
    int race = screen == 0xB || screen == 0xC, first = InterlockedExchange(&g_leverStart, 0) != 0, begun = race && *inRace == 0;
    *inRace = race;
    if (begun)
        wl_log("rawthrills: a race begun (screen 0x%x)%s", screen, g_firstGear ? ": the lever in 1st" : "");
    return g_firstGear && (first || begun);
}

// An input of the JAMMA games' tables (g_carInputs in g_inputs' order), by its name in Nicktoons'
// (it has fewer)
static int jamma_pressed(int i)
{
    if (g_jammaInputs != g_kartInputs)
        return held(g_jammaInputs, i);
    WlInput *in = wl_input_find(g_inputs[i].name);
    return in && wl_input_get(in) != 0;
}

static int jamma_value(int i)
{
    if (g_jammaInputs != g_kartInputs)
        return wl_input_get(&g_jammaInputs[i]);
    WlInput *in = wl_input_find(g_inputs[i].name);
    return in ? wl_input_get(in) : g_inputs[i].rawRest;
}

static void make_reports(unsigned char r[3][4])
{
    unsigned char switches = 0, panel = 0, bike = 0;
    if (jamma_pressed(RT_COIN))
        switches |= 0x01;
    if (jamma_pressed(RT_START))
        switches |= 0x02;
    if (jamma_pressed(RT_HANDBRAKE))
        switches |= 0x08;
    if (jamma_pressed(RT_SERVICE))
        switches |= 0x10;
    if (jamma_pressed(RT_TEST))
        switches |= 0x20;
    if (jamma_pressed(RT_VOLUP))
        panel |= 0x04;
    if (jamma_pressed(RT_VOLDOWN))
        panel |= 0x08;
    if (jamma_pressed(RT_VIEW))
        bike |= 0x01;
    if (jamma_pressed(RT_BUTTON2))
        bike |= 0x02;
    if (jamma_pressed(RT_BUTTON3))
        bike |= 0x04;
    if (jamma_pressed(RT_TUNES))
        bike |= 0x08;
    int up = jamma_pressed(RT_GEARUP), down = jamma_pressed(RT_GEARDOWN);
    // In their service menu (their game mode 6) the lever moves through it, pulled back (GearUp)
    // down, pushed (GearDown) up, as the panel's buttons their menus also take (The Fast and the
    // Furious and its Drift: "View1/View3", BUTTON 3 down, VIEW up; Super Bikes: TUNES down, VIEW
    // up; a panel may lack them), the gear kept
    static const struct
    {
        const RtGame *game;
        unsigned modeVar;
        unsigned char downBit, upBit;
    } menus[] = {{&g_fnf, 0x5ab0b0, 0x04, 0x01}, {&g_drift, 0x59a3d4, 0x04, 0x01}, {&g_superbikes, 0x57eb8c, 0x08, 0x01}};
    for (int i = 0; i < (int)(sizeof menus / sizeof menus[0]); i++)
        if (g_jamma == menus[i].game && *(volatile unsigned *)at(menus[i].modeVar) == 6)
        {
            if (up)
                bike |= menus[i].downBit;
            if (down)
                bike |= menus[i].upBit;
            up = down = 0;
        }
    if (g_jamma->gears == GEARS_SEQUENTIAL)
    {
        // SHIFT; in a race input 0x1006, else the brake (the garage's neon colour)
        if (up)
            bike |= 0x10;
        if (down)
        {
            unsigned state = *(volatile unsigned *)at(g_jamma->gameState);
            if (state == 0xB || state == 0xC)
                bike |= 0x20;
            else
                switches |= 0x08;
        }
    }
    else if (g_jamma->gears == GEARS_LEVER)
    {
        static int inRace = -1;
        if (rt_lever_first(&inRace))
            g_lever = 0;
        // stepped by GearUp / GearDown, the gear kept (from neutral, GearUp gives the 1st)
        if (up && !g_leverUp && g_lever < 3)
            g_lever++;
        if (down && !g_leverDown && g_lever > 0)
            g_lever--;
        // Gear1..Gear4 held: that position; all released, neutral
        int h = -1;
        for (int g = 0; g < 4; g++)
            if (jamma_pressed(RT_GEAR1 + g))
                h = g;
        if (h >= 0)
            g_lever = h;
        else if (g_leverH)
            g_lever = -1;
        g_leverH = h >= 0;
        if (g_lever >= 0)
            bike |= LEVER_4[g_lever];
    }
    g_leverUp = up;
    g_leverDown = down;
    int brake = jamma_value(RT_BRAKE);
    if (g_jamma->brakePedalSwitch && brake > 1 + 254 / 3)
        switches |= 0x08;
    bike = (unsigned char)((~bike & 0x0F) | (bike & 0xF0)); // the buttons active low, the gear switches high
    r[0][0] = 4, r[0][1] = 0x80, r[0][2] = (unsigned char)~switches, r[0][3] = (unsigned char)~panel;
    r[1][0] = 4, r[1][1] = 0xA0, r[1][2] = (unsigned char)jamma_value(RT_GAS), r[1][3] = (unsigned char)brake;
    r[2][0] = 4, r[2][1] = (unsigned char)(0xC0 | keypad_key()), r[2][2] = (unsigned char)jamma_value(RT_STEERING), r[2][3] = bike;
}

typedef void(__cdecl *ParseFn)(unsigned char *report);

static DWORD WINAPI board_thread(void *)
{
    ParseFn parse = (ParseFn)at(g_jamma->parser.va);
    // the DIP switches (active low): 0x80 the link (networking), 0x07 the machine ID - 1; alone, the
    // link off and machine 1
    unsigned char on = wl_link_count() ? (unsigned char)(0x80 | ((wl_link_cabinet() - 1) & 7)) : 0;
    wl_log("rawthrills: %s: DIP switches 0x%02x (%s, machine ID %d)", g_title, on, on ? "the link on" : "alone", (on & 7) + 1);
    for (;;)
    {
        unsigned char dips[4] = {4, 0xE0, (unsigned char)~on, 1};
        parse(dips);
        unsigned char r[3][4];
        make_reports(r);
        for (int i = 0; i < 3; i++)
            parse(r[i]);
        Sleep(4);
    }
}

// The board's init (cdecl, its result unused): no device, windowsloader's thread instead of the game's
static unsigned __cdecl board_init(void)
{
    wl_log("rawthrills: %s: the JAMMA USB board's reports from windowsloader's inputs", g_title);
    CloseHandle(CreateThread(NULL, 0, board_thread, NULL, 0, NULL));
    return 0;
}

// The motor's force (cdecl u8(float -1..1, > 0 pushing left)): played, the byte the game would send
static unsigned char __cdecl motor_force(float f)
{
    f = f != f ? 0.0f : f < -1 ? -1.0f : f > 1 ? 1.0f : f;
    force(f);
    unsigned char b = (unsigned char)((f < 0 ? -f : f) * 127.0f) & 0x7F;
    return f < 0 ? (unsigned char)(b | 0x80) : b;
}

// ------------------------------------------------------------------------------
// The lamps of The Fast and the Furious, its Drift, SuperCars and Dirty Drivin', named in the menu as their Lamp
// Test menus name them, sent to the outputs: RawLamps and lamp0.. in the menu's order, each lamp's
// own name beside (LampView1..., NOTES.md "Name the outputs"). SuperCars' lights have a brightness:
// brightView1... 0-255, their LampView1... 1 from half of it on, as Super Bikes 2's (one only
// seen lit under half: at any brightness)
// ------------------------------------------------------------------------------

struct RtLamp
{
    unsigned bit;       // the game's bit
    const char *lamp;   // its own output (LampStart)
    const char *bright; // its brightness's (brightStart), NULL without one
    const char *name;   // the menu's (WL_N)
    bool dim;           // only seen lit under half: its own output 1 at any brightness
};

static const RtLamp *g_lamps;
static int g_lampCount, g_lampLit[32], g_lampBright[32];
static unsigned g_lampsSent = ~0u;

static void lamps_declare(const RtLamp *lamps, int count, const char *board)
{
    static const char *names[32], *own[32];
    g_lamps = lamps;
    for (int i = 0; i < count; i++)
        names[i] = wl_tr(lamps[i].name);
    wl_outputs_name_lamps(board, names, count);
    // On or off only: the lamp's own name is lamp<n>'s value. With a brightness: values of their own
    for (int i = 0; i < count; i++)
        own[i] = lamps[i].bright ? NULL : lamps[i].lamp;
    wl_outputs_lamp_outputs(own, count);
    for (int i = 0; i < count; i++)
        g_lampLit[i] = lamps[i].bright ? wl_outputs_declare_value(lamps[i].lamp, "bit (0/1)", names[i]) : -1;
    for (int i = 0; i < count; i++)
        g_lampBright[i] = lamps[i].bright ? wl_outputs_declare_value(lamps[i].bright, wl_tr("intensité (0-255)"), names[i]) : -1;
    g_lampCount = count; // lamps_set sends them from now on
}

// The game's lamp bits (mask), each lamp's brightness 0-255 (NULL: on or off)
static void lamps_set(unsigned mask, const int *bright)
{
    unsigned bits = 0;
    for (int i = 0; i < g_lampCount; i++)
    {
        int level = (mask & g_lamps[i].bit) ? (bright ? bright[i] : 255) : 0;
        if (level > 0)
            bits |= 1u << i;
        if (g_lampBright[i] >= 0)
            wl_outputs_value(g_lampBright[i], level);
        if (g_lampLit[i] >= 0)
            wl_outputs_value(g_lampLit[i], level >= (g_lamps[i].dim ? 1 : 128));
    }
    if (bits != g_lampsSent)
    {
        g_lampsSent = bits;
        wl_outputs_lamps(bits, g_lampCount);
    }
}

// The Fast and the Furious: its board's lamp byte (+0x86760, cdecl, sent to the JAMMA USB board,
// absent here). Its Lamp Test: 1 0x80, 2 0x40, 3 0x20 (the view buttons 1 to 3), Tunes 0x08, Start 0x10
static const Site FNF_LAMPS = {0x486760, {0x51, 0xa1, 0x28, 0x6b, 0x5b, 0x03, 0x85, 0xc0}, 8};
static const RtLamp FNF_LAMP_LIST[] = {{0x80, "LampView1", NULL, WL_N("Lampe 1 (1 Lamp)")},
                                       {0x40, "LampView2", NULL, WL_N("Lampe 2 (2 Lamp)")},
                                       {0x20, "LampView3", NULL, WL_N("Lampe 3 (3 Lamp)")},
                                       {0x08, "LampTunes", NULL, WL_N("Lampe TUNES (Tunes Lamp)")},
                                       {0x10, "LampStart", NULL, WL_N("Lampe START (Start Lamp)")}};
// Drift: the same (+0xd9d40), the byte kept at 0x45b86be. Its Lamp Test: View1 0x80, View2 0x40,
// View3 0x20, Start 0x08, Music 0x10
static const Site DRIFT_LAMPS = {0x4d9d40, {0x8b, 0x0d, 0xb8, 0x86, 0x5b, 0x04, 0x8a, 0x44, 0x24, 0x04}, 10};
static const RtLamp DRIFT_LAMP_LIST[] = {{0x80, "LampView1", NULL, WL_N("Lampe VIEW1 (View1 Lamp)")},
                                         {0x40, "LampView2", NULL, WL_N("Lampe VIEW2 (View2 Lamp)")},
                                         {0x20, "LampView3", NULL, WL_N("Lampe VIEW3 (View3 Lamp)")},
                                         {0x08, "LampStart", NULL, WL_N("Lampe START (Start Lamp)")},
                                         {0x10, "LampTunes", NULL, WL_N("Lampe MUSIC (Music Lamp)")}};

static void __cdecl jamma_lamps(unsigned char mask)
{
    if (g_jamma == &g_drift)
        *(volatile unsigned char *)at(0x45b86be) = mask;
    lamps_set(mask, NULL);
}

static void jamma_lamps_install(void)
{
    const int drift = g_jamma == &g_drift;
    const Site *site = drift ? &DRIFT_LAMPS : &FNF_LAMPS;
    if (!site_ok(site))
    {
        wl_log("rawthrills: %s: unexpected code at 0x%x (its lamps): not sent", g_title, site->va);
        return;
    }
    redirect(site->va, (void *)jamma_lamps, "board's lamps (to the outputs)");
    if (drift)
        lamps_declare(DRIFT_LAMP_LIST, 5, WL_N("la carte JAMMA USB (lampes)"));
    else
        lamps_declare(FNF_LAMP_LIST, 5, WL_N("la carte JAMMA USB (lampes)"));
}

// ------------------------------------------------------------------------------
// Nicktoons' 3DNow! maths, in SSE2: only whole straight-line blocks between FEMMS, each one checked
// by its FNV-1a. The XMM registers are kept (the block's are saved on the stack and given back),
// the flags too; the loads and stores stay 64 bits
// ------------------------------------------------------------------------------

struct NtBlock
{
    unsigned va;
    int size;
    unsigned fnv;
};

static const NtBlock NT_BLOCKS[] = {
    {0x427ef2, 41, 0xb7624eed}, {0x427ffa, 41, 0x9adf893d}, {0x42809e, 41, 0x9adf893d}, {0x4281b6, 41, 0x9adf893d},
    {0x4282be, 41, 0x9adf893d}, {0x428362, 41, 0x9adf893d}, {0x4284ad, 41, 0x9adf893d}, {0x42853a, 41, 0x9adf893d},
    {0x428f78, 41, 0x9adf893d}, {0x429080, 41, 0x9adf893d}, {0x429124, 41, 0x9adf893d}, {0x42923c, 41, 0x9adf893d},
    {0x429344, 41, 0x9adf893d}, {0x4293e8, 41, 0x9adf893d}, {0x429544, 41, 0x9adf893d}, {0x429606, 41, 0x9adf893d},
    {0x429729, 41, 0x9adf893d}, {0x429850, 41, 0x9adf893d}, {0x429920, 41, 0x9adf893d}, {0x429a28, 41, 0x9adf893d},
    {0x429acc, 41, 0x9adf893d}, {0x429be4, 41, 0x9adf893d}, {0x429cec, 41, 0x9adf893d}, {0x429d90, 41, 0x9adf893d},
    {0x429fae, 41, 0x6ff678a1}, {0x42a054, 41, 0xf2a08e81}, {0x42a196, 41, 0xf2a08e81}, {0x42a215, 41, 0xf2a08e81},
    {0x42a364, 41, 0xf2a08e81}, {0x42a40a, 41, 0xf2a08e81}, {0x42a508, 41, 0xf2a08e81}, {0x42a5be, 41, 0xf2a08e81},
    {0x42a6b6, 41, 0xf2a08e81}, {0x42a777, 41, 0xf2a08e81}, {0x42a7ec, 41, 0xf2a08e81}, {0x442385, 45, 0xa97d3876},
    {0x4423e0, 47, 0x263a0709}, {0x4424d3, 45, 0xb987f396}, {0x44265f, 45, 0xb987f396}, {0x4426d3, 45, 0xb987f396},
    {0x442838, 48, 0xcb1f63c0}, {0x442a4d, 48, 0x3d448f60}, {0x4909eb, 54, 0xc2574052}, {0x4916a0, 458, 0x17acddb9},
    {0x4b4c10, 47, 0x13282f8b}, {0x4b8278, 45, 0x6c04b1e6}, {0x4b83d2, 41, 0xa9404805}, {0x4b8633, 45, 0x6c04b1e6},
    {0x4b872f, 41, 0xa9404805}, {0x4b8b3d, 41, 0x72ff9bf5}, {0x4b90f4, 41, 0x1157fa85}, {0x4b917c, 41, 0x95fd33a5},
    {0x4b9308, 41, 0x95fd33a5}, {0x4b9343, 41, 0x95fd33a5}, {0x4b93cb, 41, 0x95fd33a5}, {0x4b961d, 41, 0x95fd33a5},
    {0x4b966d, 41, 0x95fd33a5}, {0x4b9b8a, 41, 0xc7b4d12d}, {0x4b9bdb, 41, 0x7fa6879d}, {0x4b9d4f, 41, 0x7fa6879d},
    {0x4b9d8a, 41, 0x7fa6879d}, {0x4b9df8, 41, 0x7fa6879d}, {0x4ba087, 41, 0x1157fa85}, {0x4ba32b, 41, 0x86bac159},
    {0x4ba496, 45, 0x0d71ea3a}, {0x4ba50a, 45, 0x98e6a522}, {0x4ba57a, 45, 0x98e6a522}, {0x4ba62e, 41, 0x86bac159},
    {0x4ba666, 41, 0x120d9a41}, {0x4ba749, 41, 0x86bac159}, {0x4ba781, 41, 0x86bac159}, {0x4bbf59, 41, 0x47580435},
    {0x4bc049, 41, 0x47580435}, {0x4bc194, 41, 0x47580435}, {0x4bc83c, 45, 0xecb22022}, {0x4bcb20, 45, 0x8604d3de},
    {0x4bcc6f, 45, 0xb5d368da}, {0x4bcd79, 45, 0xadf2ab1a}, {0x4bcecb, 45, 0xadf2ab1a}, {0x4c763d, 45, 0x6c04b1e6},
    {0x4c778d, 41, 0xa9404805}, {0x4c79d7, 45, 0x6c04b1e6}, {0x4c7ac3, 41, 0xa9404805}, {0x4c7d8e, 41, 0x2b220175},
    {0x4c7de5, 45, 0x688b27e2}, {0x4c7e99, 41, 0x2b220175}, {0x4c7ed1, 41, 0x7163eced}, {0x4c80a9, 45, 0x74e11dfa},
    {0x4c8120, 45, 0x688b27e2}, {0x4c823e, 41, 0x2b220175}, {0x4c8276, 41, 0x2b220175}, {0x4c88d4, 44, 0xd275922b},
    {0x4c8a4f, 41, 0x1157fa85}, {0x4c8a8a, 41, 0x1157fa85}, {0x4c8b13, 41, 0x1157fa85}, {0x4c8d46, 41, 0x1157fa85},
    {0x4c8d9b, 41, 0x1157fa85}, {0x4d4a14, 45, 0xa9edaae6}, {0x4d4b0f, 45, 0x409a9f86}, {0x4d4cf5, 45, 0x1c998922},
    {0x4d4da0, 41, 0x5978a66d}, {0x4d7e7c, 41, 0x26aa5e79}, {0x4d7ea5, 41, 0x2827905d}, {0x4d800e, 41, 0x26aa5e79},
    {0x4d8037, 41, 0xde56f615},
};

static const int NT_STACK = 144; // 8 XMM registers and a spare one

struct Code
{
    unsigned char b[2048];
    int n;
    int ok;
};

static void emit(Code *c, const void *bytes, int length)
{
    if (c->n + length > (int)sizeof c->b)
    {
        c->ok = 0;
        return;
    }
    memcpy(c->b + c->n, bytes, length);
    c->n += length;
}

static void emit1(Code *c, unsigned char b)
{
    emit(c, &b, 1);
}

static void emit32(Code *c, int v)
{
    emit(c, &v, 4);
}

// One ModRM operand copied (out, its length), the references to the original stack moved by the
// space reserved for the XMM registers; 0 for an unusual ESP addressing
static int nt_operand(const unsigned char *code, int avail, unsigned char *out, int *outLen, int *used)
{
    if (avail < 1)
        return 0;
    unsigned char m = code[0];
    int mode = m >> 6, rm = m & 7, n = 1, stack = 0, absolute = mode == 0 && rm == 5;
    int o = 0;
    out[o++] = m;
    if (mode != 3 && rm == 4)
    {
        if (avail < 2)
            return 0;
        unsigned char sib = code[1];
        n = 2;
        out[o++] = sib;
        stack = (sib & 7) == 4;
        if (stack && ((sib >> 3) & 7) != 4)
            return 0;
        absolute = mode == 0 && (sib & 7) == 5;
    }
    int count = mode == 1 ? 1 : (mode == 2 || absolute) ? 4 : 0;
    if (n + count > avail)
        return 0;
    if (stack)
    {
        int disp = count == 0 ? 0 : count == 1 ? (signed char)code[n] : *(const int *)(code + n);
        out[0] = (unsigned char)((m & 0x3f) | 0x80);
        disp += NT_STACK;
        memcpy(out + o, &disp, 4);
        o += 4;
    }
    else
    {
        memcpy(out + o, code + n, count);
        o += count;
    }
    *outLen = o;
    *used = n + count;
    return 1;
}

// movups [esp + offset], xmm (store) or movups xmm, [esp + offset] (load)
static void xmm_stack(Code *c, int reg, int offset, int load)
{
    unsigned char op[4] = {0x0f, (unsigned char)(load ? 0x10 : 0x11), (unsigned char)(0x84 | (reg << 3)), 0x24};
    emit(c, op, 4);
    emit32(c, offset);
}

static int nt_translate(const unsigned char *code, int len, Code *c)
{
    c->n = 0;
    c->ok = 1;
    if (len < 4 || code[0] != 0x0f || code[1] != 0x0e || code[len - 2] != 0x0f || code[len - 1] != 0x0e)
        return 0;
    static const unsigned char head[5] = {0x0f, 0x77, 0x8d, 0xa4, 0x24}; // emms; lea esp, [esp - NT_STACK]
    emit(c, head, 5);
    emit32(c, -NT_STACK);
    for (int r = 0; r < 8; r++)
        xmm_stack(c, r, r * 16, 0);
    int p = 2;
    while (p < len - 2)
    {
        unsigned char op = code[p++];
        unsigned char arg[8];
        int argLen, used;
        if (op >= 0xb8 && op <= 0xbf) // mov r32, imm32
        {
            if (p + 4 > len)
                return 0;
            emit1(c, op);
            emit(c, code + p, 4);
            p += 4;
        }
        else if (op == 0x8b) // mov r32, r/m32
        {
            if (!nt_operand(code + p, len - p, arg, &argLen, &used))
                return 0;
            emit1(c, op);
            emit(c, arg, argLen);
            p += used;
        }
        else if (op == 0x0f)
        {
            if (p >= len)
                return 0;
            unsigned char op2 = code[p++];
            if (!nt_operand(code + p, len - p, arg, &argLen, &used))
                return 0;
            p += used;
            int reg = (arg[0] >> 3) & 7, regForm = (arg[0] >> 6) == 3;
            if (op2 == 0x0d) // AMD's prefetch, only a hint
            {
            }
            else if (op2 == 0x6f) // movq mm, mm/m64: movq xmm, xmm/m64
            {
                static const unsigned char o[3] = {0xf3, 0x0f, 0x7e};
                emit(c, o, 3);
                emit(c, arg, argLen);
            }
            else if (op2 == 0x7f) // movq mm/m64, mm: movq xmm/m64, xmm
            {
                static const unsigned char o[3] = {0x66, 0x0f, 0xd6};
                emit(c, o, 3);
                emit(c, arg, argLen);
            }
            else if (op2 == 0x62 && regForm) // punpckldq
            {
                static const unsigned char o[3] = {0x66, 0x0f, 0x62};
                emit(c, o, 3);
                emit(c, arg, argLen);
            }
            else if (op2 == 0x6a && regForm) // punpckhdq: MMX's high dword is lane 1, SSE's high half lanes 2-3
            {
                unsigned char s[4] = {0x0f, 0xc6, arg[0], 0x55};                                        // shufps reg, rm, 0x55
                unsigned char d[5] = {0x66, 0x0f, 0x70, (unsigned char)(0xc0 | (reg << 3) | reg), 0xd8}; // pshufd reg, reg, 0xd8
                emit(c, s, 4);
                emit(c, d, 5);
            }
            else if (op2 == 0x0f) // 3DNow!: its operation after the operand
            {
                if (p >= len)
                    return 0;
                unsigned char math = code[p] == 0x9e ? 0x58 : code[p] == 0x9a ? 0x5c : code[p] == 0xb4 ? 0x59 : 0; // pfadd, pfsub, pfmul
                if (!math)
                    return 0;
                p++;
                if (regForm)
                {
                    emit1(c, 0x0f);
                    emit1(c, math);
                    emit(c, arg, argLen);
                }
                else
                {
                    // SSE's packed maths would read 16 bytes: the 8 bytes loaded in a spare register first
                    int temp = (reg + 1) & 7;
                    xmm_stack(c, temp, 128, 0);
                    unsigned char o[4] = {0xf3, 0x0f, 0x7e, (unsigned char)((arg[0] & 0xc7) | (temp << 3))};
                    emit(c, o, 4);
                    emit(c, arg + 1, argLen - 1);
                    unsigned char m[3] = {0x0f, math, (unsigned char)(0xc0 | (reg << 3) | temp)};
                    emit(c, m, 3);
                    xmm_stack(c, temp, 128, 1);
                }
            }
            else
                return 0;
        }
        else
            return 0;
    }
    if (p != len - 2)
        return 0;
    for (int r = 0; r < 8; r++)
        xmm_stack(c, r, r * 16, 1);
    static const unsigned char tail[3] = {0x8d, 0xa4, 0x24}; // lea esp, [esp + NT_STACK]
    emit(c, tail, 3);
    emit32(c, NT_STACK);
    static const unsigned char emms[2] = {0x0f, 0x77};
    emit(c, emms, 2);
    return c->ok;
}

static int nicktoons_3dnow(void)
{
    if (IsProcessorFeaturePresent(PF_3DNOW_INSTRUCTIONS_AVAILABLE))
    {
        wl_log("rawthrills: %s: this processor has 3DNow!, the game's maths left as they are", g_title);
        return 1;
    }
    const int count = (int)(sizeof NT_BLOCKS / sizeof NT_BLOCKS[0]);
    static Code blocks[sizeof NT_BLOCKS / sizeof NT_BLOCKS[0]];
    int total = 0;
    for (int i = 0; i < count; i++)
    {
        const unsigned char *code = at(NT_BLOCKS[i].va);
        unsigned h = 2166136261u;
        for (int k = 0; k < NT_BLOCKS[i].size; k++)
            h = (h ^ code[k]) * 16777619u;
        if (h != NT_BLOCKS[i].fnv || !nt_translate(code, NT_BLOCKS[i].size, &blocks[i]))
        {
            wl_log("rawthrills: %s: unexpected 3DNow! block at 0x%x: none translated", g_title, NT_BLOCKS[i].va);
            return 0;
        }
        total += blocks[i].n + 5;
    }
    unsigned char *mem = (unsigned char *)VirtualAlloc(NULL, total, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!mem)
        return 0;
    unsigned char *dest = mem;
    for (int i = 0; i < count; i++)
    {
        memcpy(dest, blocks[i].b, blocks[i].n);
        unsigned char *jmp = dest + blocks[i].n;
        unsigned back = NT_BLOCKS[i].va + NT_BLOCKS[i].size;
        jmp[0] = 0xE9;
        *(int *)(jmp + 1) = (int)(back - ((unsigned)(size_t)jmp + 5));
        blocks[i].n = (int)(dest - mem); // now its place in mem
        dest = jmp + 5;
    }
    DWORD old;
    VirtualProtect(mem, total, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), mem, total);
    for (int i = 0; i < count; i++)
    {
        unsigned char *site = at(NT_BLOCKS[i].va);
        unsigned char jmp[5] = {0xE9};
        *(int *)(jmp + 1) = (int)((unsigned)(size_t)(mem + blocks[i].n) - ((unsigned)(size_t)site + 5));
        VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &old);
        memcpy(site, jmp, 5);
        VirtualProtect(site, 5, old, &old);
        FlushInstructionCache(GetCurrentProcess(), site, 5);
    }
    wl_log("rawthrills: %s: its %d 3DNow! blocks played in SSE2 (this processor has no 3DNow!)", g_title, count);
    return 1;
}

static int install_jamma(const RtGame *g, int nicktoons)
{
    const Site *sites[] = {&g->boardInit, &g->parser, &g->boardCheck, &g->basePath, &g->keyboardHeld, &g->keyboardOnce,
                           &g->io, &g->shiftDownKey, &g->ffb, nicktoons ? &NT_BOARD_SEND : &g->ffb, nicktoons ? &NT_FEATURE_CHECK : &g->ffb};
    if (!sites_ok(sites, (int)(sizeof sites / sizeof sites[0])))
        return 0;
    if (nicktoons && !nicktoons_3dnow())
        return 0;
    g_jamma = g;
    if (nicktoons)
    {
        // a real object, the game's status paths may read it
        static unsigned char device[256];
        unsigned p = (unsigned)(size_t)device;
        put(NT_BOARD_STATE, &p, 4, "JAMMA USB board object (present)");
        put(NT_BOARD_SEND.va, RET0, 3, "JAMMA USB board's lamps and watchdog (taken)");
        put(NT_FEATURE_CHECK.va, RET1, 6, "cabinet's HASP feature check (passed)");
    }
    redirect(g->boardInit.va, (void *)board_init, "JAMMA USB board init");
    put(g->boardCheck.va, NOPS, 2, "board status check");
    put(g->basePath.va, RET0, 3, "files' base path (left empty)");
    put(g->keyboardHeld.va, RET0, 3, "keyboard controls (held)");
    put(g->keyboardOnce.va, RET0, 3, "keyboard controls (pressed once)");
    if (g->gears == GEARS_SEQUENTIAL)
    {
        static const unsigned char push1006[5] = {0x68, 0x06, 0x10, 0x00, 0x00};
        put(g->shiftDownKey.va, push1006, 5, "shift down (input 0x1006)");
    }
    if (g->ffb.va)
        redirect(g->ffb.va, (void *)motor_force, "wheel motor force");
    unsigned board = 0x1000; // the board's controls only
    if (g->ioKind == IO_WRITE)
        put(g->io.va, NOPS, g->io.length, "keyboard and mouse controls (off)");
    else if (g->ioKind == IO_STORE)
    {
        if (put(g->io.va, NOPS, g->io.length, "keyboard and mouse controls (off)"))
            *(volatile unsigned *)at(g->ioVar) = board;
    }
    else
    {
        unsigned char code[16];
        memcpy(code, g->io.bytes, g->io.length);
        memcpy(code + g->io.length - 4, &board, 4);
        put(g->io.va, code, g->io.length, "keyboard and mouse controls (off)");
    }
    if (g->gears == GEARS_LEVER)
        car_inputs();
    g_jammaInputs = nicktoons ? g_kartInputs : g->gears == GEARS_LEVER ? g_carInputs : g_inputs;
    if (nicktoons)
        wl_inputs_set_table(g_kartInputs, (int)(sizeof g_kartInputs / sizeof g_kartInputs[0]));
    else if (g_jammaInputs == g_carInputs)
        wl_inputs_set_table(g_carInputs, RT_CAR_COUNT);
    else
        wl_inputs_set_table(g_inputs, RT_COUNT);
    wl_game_set_boards("Controls on Raw Thrills JAMMA USB board (its reports given to the game's parser)",
                       g->ffb.va ? "Motor board: the wheel's motor by the parallel port (its force played)" : NULL);
    return 1;
}

// ------------------------------------------------------------------------------
// H2Overdrive: the JAMMA USB board as an object of the game
// ------------------------------------------------------------------------------

enum
{
    H2_STEERING,
    H2_GAS, // the throttle lever pushed forward
    H2_BRAKE, // pulled back into reverse
    H2_COIN,
    H2_START,
    H2_SERVICE,
    H2_TEST,
    H2_VIEW,
    H2_VIEW2,
    H2_VIEW3,
    H2_BOOST, // START's input too
    H2_VOLUP,
    H2_VOLDOWN,
    H2_COUNT
};

static WlInput g_h2oInputs[H2_COUNT] = {
    {"Steering", "P1_Steer", WL_INPUT_AXIS, 0, 255, 128},
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 0, 255, 0},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 1, 255, 1},
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0},
    {"Start", "P1_Start", WL_INPUT_SWITCH, 0, 1, 0},
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},
    {"View", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"View2", "View2", WL_INPUT_SWITCH, 0, 1, 0},
    {"View3", "View3", WL_INPUT_SWITCH, 0, 1, 0},
    {"Boost", "Nitro", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeUp", "VolumeUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeDown", "VolumeDown", WL_INPUT_SWITCH, 0, 1, 0},
};

static const Site H2_OPEN = {0x441c20, {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8, 0x81, 0xec, 0x4c, 0x02, 0x00, 0x00}, 12};
static const Site H2_POLL = {0x482b20, {0x83, 0xec, 0x24, 0xa1, 0x38, 0x69, 0x69, 0x00, 0x33, 0xc4}, 10}; // 181 bytes long
static const Site H2_PARSER = {0x4825f0, {0x56, 0x8b, 0xf1, 0x80, 0x3e, 0x04, 0x75, 0x5a, 0x0f, 0xb6, 0x4e, 0x01}, 12}; // eax device, ecx report
static const Site H2_STATUS = {0x441b30, {0x51, 0xa1, 0x94, 0xca, 0x74, 0x00}, 6};
static const Site H2_PRESSDET = {0x42d590, {0xa1, 0x18, 0xca, 0x6a, 0x00, 0x85, 0xc0}, 7};
static const Site H2_MOVIE_SOUND = {0x501b70, {0x74, 0x0b, 0x8d, 0x4c, 0x24, 0x0c}, 6};
static const unsigned H2_PRESENT = 0x74ca94, H2_CRITICAL = 0x74cc98, H2_FRAME_TS = 0x6aca18, H2_INPUT = 0x78b064;
static const unsigned H2_FORCE = 0x792c58; // the wheel's force (> 0 pushing right), its spring's stiffness before it (0..1.25)
// Its network card's settings (+0x59c610): read from the registry (the DHCP service, the card's
// EnableDHCP, IPAddress, SubnetMask); a card on DHCP is made static (the registry written), then the
// cabinet rebooted at once (+0x4b4135), before the attract: on a PC on DHCP, at each start. Made to
// return 0, nothing to change, linked or not (the link's addresses are LINK's)
static const Site H2_NETCARD = {0x59c610, {0x81, 0xec, 0x18, 0x03, 0x00, 0x00, 0xa1, 0x38, 0x69, 0x69, 0x00}, 11};
// Its link: player k's address is 192.168.1.(10 + k), k its position (Settings2.xml m_Network
// m_uPosition, 1..8, read at +0x5457de, mov eax, [0x78a51c]), which it adds to the PC's card
// (AddIPAddress, refused); it finds its player from the last byte of its own name's address
// (gethostbyname(gethostname()), +0x42d190, through a table of the players' bytes). Linked: those
// addresses are LINK's PCs (wl_link_virtual_net_from), its name its own of them, its position CABINET
static const Site H2_POSITION = {0x5457de, {0xa1, 0x1c, 0xa5, 0x78, 0x00}, 5};

static volatile unsigned g_h2oDevice;
static unsigned char g_h2oReport[12];

static int h2o_pressed(int i)
{
    return held(g_h2oInputs, i);
}

// The board's reports, called by the poll put in the game's place (the game's thread) before it hands them to the parser
static void __cdecl h2o_build(void)
{
    static int first;
    if (!first++)
        wl_log("rawthrills: %s: first board poll (device 0x%x)", g_title, g_h2oDevice);
    force(-read_float((unsigned)(size_t)at(H2_FORCE)));
    static double lastSpring = -1;
    double spring = read_float((unsigned)(size_t)at(H2_FORCE - 4)) / 1.25;
    spring = spring < 0 ? 0 : spring > 1 ? 1 : spring;
    if (spring != lastSpring)
    {
        lastSpring = spring;
        wl_ffb_set_effects(spring, 0, 0);
    }
    // this build swaps test and service, and the volume buttons, against the older games'
    unsigned char switches = 0, panel = 0, views = 0;
    if (h2o_pressed(H2_COIN))
        switches |= 0x01;
    if (h2o_pressed(H2_START) || h2o_pressed(H2_BOOST))
        switches |= 0x02;
    if (h2o_pressed(H2_TEST))
        switches |= 0x10;
    if (h2o_pressed(H2_SERVICE))
        switches |= 0x20;
    if (h2o_pressed(H2_VOLUP))
        panel |= 0x08;
    if (h2o_pressed(H2_VOLDOWN))
        panel |= 0x04;
    if (h2o_pressed(H2_VIEW))
        views |= 0x01;
    if (h2o_pressed(H2_VIEW2))
        views |= 0x02;
    if (h2o_pressed(H2_VIEW3))
        views |= 0x04;
    // one throttle lever: neutral at rest in the middle, forward with the gas, back with the brake
    int gas = wl_input_get(&g_h2oInputs[H2_GAS]), brake = wl_input_get(&g_h2oInputs[H2_BRAKE]);
    int lever = 128 + gas * 127 / 255 - (brake > 1 ? brake : 0) * 128 / 255;
    lever = lever < 0 ? 0 : lever > 255 ? 255 : lever;
    unsigned char r[12] = {4, 0x80, (unsigned char)~switches, (unsigned char)~panel,
                           4, 0xA0, (unsigned char)lever, (unsigned char)(brake < 1 ? 1 : brake),
                           // the view buttons active low, the gear switches (high nibble) released
                           4, (unsigned char)(0xC0 | keypad_key()), (unsigned char)wl_input_get(&g_h2oInputs[H2_STEERING]), (unsigned char)(~views & 0x0f)};
    memcpy(g_h2oReport, r, 12);
}

// The board's Open (thiscall, ecx the device): the device kept, the board marked open (+0xF0); the
// game's I/O thread not started
static unsigned __fastcall h2o_open(unsigned char *device, void *)
{
    g_h2oDevice = (unsigned)(size_t)device;
    wl_log("rawthrills: %s: board opened, device 0x%x", g_title, g_h2oDevice);
    *(volatile unsigned *)(device + 0xf0) = 1;
    return 1;
}

// GetStatusBlock (thiscall, the copy's destination on the stack, ret 4): the only board read the
// game's per-frame update makes once the board is present. The poll, then the original copy (15
// dwords and a word from +0xF4, under the board's critical section while the board is present)
static unsigned __fastcall h2o_status_block(unsigned char *device, void *, unsigned char *out)
{
    if (!out)
        return 0;
    ((void(__cdecl *)(void))at(H2_POLL.va))();
    unsigned present = *(volatile unsigned *)at(H2_PRESENT);
    CRITICAL_SECTION *cs = (CRITICAL_SECTION *)(size_t) * (volatile unsigned *)at(H2_CRITICAL);
    if (present && cs)
        EnterCriticalSection(cs);
    memcpy(out, device + 0xf4, 62);
    if (present && cs)
        LeaveCriticalSection(cs);
    return 1;
}

// The press detector: every "service / test pressed" check reads a press edge in the event
// object's ring, which the game's keyboard poller writes (off in this build). A trampoline calls
// this first: the edges of windowsloader's service and test written there, the object's +0x1C gate opened
static int g_pressLast[2];

static void __cdecl h2o_press_det(unsigned char *obj)
{
    unsigned ts = *(volatile unsigned *)at(H2_FRAME_TS);
    if (!ts)
        return; // the detector stops there too
    unsigned gi = *(volatile unsigned *)at(H2_INPUT);
    unsigned o = (unsigned)(size_t)obj;
    // the input device's Service channel (+0x19CC) and Test channel (+0x17A4)
    int svc = gi ? o == gi + 0x19cc : o == 0x78b298, test = gi ? o == gi + 0x17a4 : o == 0x78b070;
    if (!svc && !test)
        return;
    if (!*(volatile unsigned *)(obj + 0x1c))
        *(volatile unsigned *)(obj + 0x1c) = 1;
    int k = svc ? 0 : 1;
    int down = h2o_pressed(svc ? H2_SERVICE : H2_TEST);
    if (down == g_pressLast[k])
        return;
    // an edge: the ring's cursor moved (wrapping at 0x40), {ts, state} written, as the poller does
    unsigned cur = *(volatile unsigned *)(obj + 0x220);
    unsigned next = cur + 1 == 0x40 ? 0 : cur + 1;
    *(volatile unsigned *)(obj + 0x220) = next;
    *(volatile unsigned *)(obj + 0x24 + next * 8) = (unsigned)down;
    *(volatile unsigned *)(obj + 0x20 + next * 8) = ts;
    g_pressLast[k] = down;
}

// GetAsyncKeyState: the keys the game reads for service, test and the volume answered from
// windowsloader's inputs (Home / Insert service, End / Delete test, Page Up / Down the volume), for the game's calls
static SHORT(WINAPI *oGetAsyncKeyState)(int);

static SHORT WINAPI h2o_get_async_key_state(int vk)
{
    if (!wl_is_system_caller(WL_CALLER))
    {
        int i = vk == 0x24 || vk == 0x2d ? H2_SERVICE : vk == 0x23 || vk == 0x2e ? H2_TEST : vk == 0x21 ? H2_VOLUP : vk == 0x22 ? H2_VOLDOWN : -1;
        if (i >= 0)
            return h2o_pressed(i) ? (SHORT)0x8000 : 0;
    }
    return oGetAsyncKeyState(vk);
}

// The board's PortTalk driver (\\.\PortTalk, absent): the game's boot needs it open, its controls
// (0x9C402414, results not looked at) succeed
static BOOL porttalk_ioctl(DWORD code, const void *in, DWORD inSize, void *out, DWORD outSize, DWORD *returned)
{
    if (out && outSize)
        memset(out, 0, outSize);
    if (returned)
        *returned = outSize;
    return TRUE;
}

static const WlVirtualDevice g_portTalk = {"PortTalk", porttalk_ioctl, NULL, NULL, NULL, NULL};

static void call_rel(unsigned char *code, int *n, unsigned from, const void *to)
{
    code[(*n)++] = 0xE8;
    int rel = (int)((unsigned)(size_t)to - (from + *n + 4));
    memcpy(code + *n, &rel, 4);
    *n += 4;
}

static int install_h2o(void)
{
    const Site *sites[] = {&H2_OPEN, &H2_POLL, &H2_PARSER, &H2_STATUS, &H2_PRESSDET, &H2_MOVIE_SOUND};
    if (!sites_ok(sites, 6))
        return 0;
    // the poll replaced in place (53 bytes of its 181): windowsloader's reports, each handed to the parser
    // (eax the device, ecx the report), 0 returned (the board works)
    unsigned char code[80];
    int n = 0;
    unsigned poll = (unsigned)(size_t)at(H2_POLL.va);
    call_rel(code, &n, poll, (void *)h2o_build);
    for (int i = 0; i < 3; i++)
    {
        code[n++] = 0xA1; // mov eax, [g_h2oDevice]
        unsigned dev = (unsigned)(size_t)&g_h2oDevice;
        memcpy(code + n, &dev, 4);
        n += 4;
        code[n++] = 0xB9; // mov ecx, report
        unsigned rep = (unsigned)(size_t)(g_h2oReport + i * 4);
        memcpy(code + n, &rep, 4);
        n += 4;
        call_rel(code, &n, poll, at(H2_PARSER.va));
    }
    code[n++] = 0x33, code[n++] = 0xC0, code[n++] = 0xC3;
    int pollLen = n; // 53
    // the poll's free tail: the press detector's trampoline (the event object handed to
    // h2o_press_det, then the detector's first instruction and the rest of it)
    unsigned tramp = poll + pollLen;
    n = 0;
    unsigned char t[32];
    t[n++] = 0xFF, t[n++] = 0x74, t[n++] = 0x24, t[n++] = 0x04; // push dword [esp + 4]
    call_rel(t, &n, tramp, (void *)h2o_press_det);
    t[n++] = 0x83, t[n++] = 0xC4, t[n++] = 0x04;                                           // add esp, 4
    t[n++] = 0xA1, memcpy(t + n, &H2_FRAME_TS, 4), n += 4;                                  // mov eax, [frame ts]
    unsigned resume = (unsigned)(size_t)at(H2_PRESSDET.va) + 5;
    t[n++] = 0xE9;
    int rel = (int)(resume - (tramp + n + 4));
    memcpy(t + n, &rel, 4);
    n += 4;
    unsigned char jmp[5] = {0xE9};
    rel = (int)(tramp - ((unsigned)(size_t)at(H2_PRESSDET.va) + 5));
    memcpy(jmp + 1, &rel, 4);
    redirect(H2_OPEN.va, (void *)h2o_open, "JAMMA USB board's Open (answered)");
    put(H2_POLL.va, code, pollLen, "JAMMA USB board poll (our reports)");
    put(H2_POLL.va + pollLen, t, n, "press detector's trampoline (service, test)");
    put(H2_PRESSDET.va, jmp, 5, "press detector (service, test)");
    redirect(H2_STATUS.va, (void *)h2o_status_block, "JAMMA USB board status block");
    // the movies: Bink opens its own DirectSound, not FMOD's output handed to it
    static const unsigned char jmpShort = 0xEB;
    put(H2_MOVIE_SOUND.va, &jmpShort, 1, "movies' sound (Bink's own)");
    if (site_ok(&H2_NETCARD))
        put(H2_NETCARD.va, RET0, 3, "network card's settings (left as they are, no reboot)");
    wl_vdev_register(&g_portTalk);
    void *gaks = (void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetAsyncKeyState");
    if (gaks)
        wl_hook_code(gaks, (void *)h2o_get_async_key_state, (void **)&oGetAsyncKeyState, "GetAsyncKeyState (H2Overdrive's service, test, volume)");
    wl_inputs_set_table(g_h2oInputs, H2_COUNT);
    wl_game_set_boards("Controls on Raw Thrills JAMMA USB board (its reports given to the game's board object)",
                       "Motor board: the wheel's force and spring read from the game");
    return 1;
}

// ------------------------------------------------------------------------------
// SetControl: The Fast and the Furious SuperCars
// ------------------------------------------------------------------------------

enum
{
    SC_STEERING,
    SC_GAS,
    SC_BRAKE,
    SC_COIN,
    SC_START,
    SC_SERVICE,
    SC_TEST,
    SC_BUTTON1, // view
    SC_BUTTON2,
    SC_MUSIC,   // the test menu's MUSIC, 0x10004 (also its way out of Switch Test)
    SC_BUTTON3, // "3", 0x10003
    SC_BRAKESWITCH, // the digital brake
    SC_GEARUP,
    SC_GEARDOWN,
    SC_VOLUP,
    SC_VOLDOWN,
    SC_CARD,
    SC_GEAR1, // the lever's 4 positions held (an H shifter); GearUp and GearDown still step it
    SC_GEAR2,
    SC_GEAR3,
    SC_GEAR4,
    SC_COUNT
};

static WlInput g_scInputs[SC_COUNT] = {
    {"Steering", "P1_Steer", WL_INPUT_AXIS, 0, 4095, 2048},
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 1, 4095, 1},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 1, 4095, 1},
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0},
    {"Start", "P1_Start", WL_INPUT_SWITCH, 0, 1, 0},
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},
    {"View1", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"Button2", "Nitro", WL_INPUT_SWITCH, 0, 1, 0},
    {"Music", "MusicUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"Button3", "View3", WL_INPUT_SWITCH, 0, 1, 0},
    {"Handbrake", "Handbrake", WL_INPUT_SWITCH, 0, 1, 0},
    {"GearUp", "GearUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"GearDown", "GearDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeUp", "VolumeUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeDown", "VolumeDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Card", "P1_Card", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear1", "Gear1", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear2", "Gear2", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear3", "Gear3", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear4", "Gear4", WL_INPUT_SWITCH, 0, 1, 0},
};

static const Site SC_SET_CONTROL = {0x4a9510, {0x8b, 0x44, 0x24, 0x04, 0xa9, 0x00, 0x00, 0x01, 0x00}, 9};
static const Site SC_INPUT_INIT = {0x4741db, {0xe8, 0xf0, 0x59, 0x03, 0x00}, 5};
static const Site SC_BOARD_ON = {0x401ab0, {0xa1, 0xb0, 0x0a, 0x7d, 0x04, 0xa8, 0x03}, 7};
static const Site SC_BOARD_SEND = {0x4c27f0, {0x81, 0xec, 0x08, 0x04, 0x00, 0x00}, 6};
static const Site SC_BASE_PATH = {0x4a7ee0, {0x8b, 0x44, 0x24, 0x04, 0x85, 0xc0, 0x57}, 7};
static const Site SC_FFB = {0x402cf0, {0x83, 0xec, 0x08, 0x83, 0x3d, 0xc4, 0x0a, 0x7d, 0x04, 0x00}, 10};

typedef unsigned(__cdecl *SetControlFn)(unsigned code, unsigned value);

// Its lights (its Lamp Test, as Super Bikes 2's): SetControl 0x10048 a mask of 16 lights, 0x1004a a
// light's brightness (its number << 16 | 0..0xFFF; a light never given one counts lit). Its Lamp
// Test: Start 0x1, Keypad 0x2, View1 0x4, View2 0x8, View3 0x10, Music 0x20, Top Speaker 0x40, Top
// 0x80-0x200 (3), Leader 0x400, Seat 0x800, Seatback 0x1000, Pedestal 0x2000-0x8000 (3). Leader
// goes up to 48 of 255 only, in the Lamp Test as in the demo: from half on, it would stay 0
static const RtLamp SC_LAMP_LIST[] = {
    {0x4, "LampView1", "brightView1", WL_N("Lumière VIEW1 (View1 Light)")},
    {0x8, "LampView2", "brightView2", WL_N("Lumière VIEW2 (View2 Light)")},
    {0x10, "LampView3", "brightView3", WL_N("Lumière VIEW3 (View3 Light)")},
    {0x1, "LampStart", "brightStart", WL_N("Lumière START (Start Light)")},
    {0x20, "LampTunes", "brightTunes", WL_N("Lumière MUSIC (Music Light)")},
    {0x80, "LampTop1", "brightTop1", WL_N("Lumière du haut 1 (Top Lights)")},
    {0x100, "LampTop2", "brightTop2", WL_N("Lumière du haut 2 (Top Lights)")},
    {0x200, "LampTop3", "brightTop3", WL_N("Lumière du haut 3 (Top Lights)")},
    {0x400, "LampLeader", "brightLeader", WL_N("Lumière Leader (Leader Light)"), true},
    {0x800, "LampSeat", "brightSeat", WL_N("Lumières du siège (Seat Lights)")},
    {0x2000, "LampPedestal1", "brightPedestal1", WL_N("Socle 1 (Pedestal Lights)")},
    {0x4000, "LampPedestal2", "brightPedestal2", WL_N("Socle 2 (Pedestal Lights)")},
    {0x8000, "LampPedestal3", "brightPedestal3", WL_N("Socle 3 (Pedestal Lights)")},
    {0x40, "LampTopSpeaker", "brightTopSpeaker", WL_N("Haut-parleur du haut (Top Speaker Lights)")},
    {0x2, "LampKeypad", "brightKeypad", WL_N("Clavier (Keypad Light)")},
    {0x1000, "LampSeatback", "brightSeatback", WL_N("Dossier (Seatback Lights)")}};
static volatile LONG g_scLightMask, g_scBright[16];
static volatile LONG g_scBrightKnown; // the lights given a brightness

static unsigned(__cdecl *oScSet)(unsigned, unsigned);
static unsigned __cdecl sc_set_control(unsigned code, unsigned value)
{
    if (code == 0x10048 || code == 0x1004a)
    {
        if (code == 0x10048)
            InterlockedExchange(&g_scLightMask, (LONG)(value & 0xffff));
        else
        {
            InterlockedExchange(&g_scBright[(value >> 16) & 15], (LONG)(value & 0xfff));
            InterlockedOr(&g_scBrightKnown, 1 << ((value >> 16) & 15));
        }
        int bright[16];
        for (int i = 0; i < 16; i++)
        {
            int light = 0;
            while (light < 16 && !(SC_LAMP_LIST[i].bit >> light & 1))
                light++;
            bright[i] = (g_scBrightKnown >> light & 1) ? (int)(g_scBright[light] >> 4) : 255;
        }
        lamps_set((unsigned)g_scLightMask, bright);
    }
    return oScSet(code, value);
}

// The force board's force (cdecl, -1..1, > 0 pushing left)
static void __cdecl sc_force(float f)
{
    force(f);
}

static DWORD WINAPI sc_thread(void *)
{
    SetControlFn set = (SetControlFn)at(SC_SET_CONTROL.va);
    // switch codes 0x10000 + n of each input
    static const struct
    {
        int input;
        unsigned code;
    } switches[] = {{SC_START, 0x10000}, {SC_BUTTON1, 0x10001}, {SC_BUTTON2, 0x10002}, {SC_BUTTON3, 0x10003}, {SC_MUSIC, 0x10004},
                    {SC_COIN, 0x10009}, {SC_TEST, 0x1000b}, {SC_SERVICE, 0x1000c}, {SC_VOLUP, 0x1000e}, {SC_VOLDOWN, 0x1000f},
                    {SC_BRAKESWITCH, 0x10010}};
    static const unsigned keypadCodes[12] = {0x10081, 0x10082, 0x10083, 0x10084, 0x10085, 0x10086, 0x10087, 0x10088, 0x10089, 0x1008a, 0x10080, 0x1008b};
    unsigned sent = 0xFFFFFFFF; // every switch sent the first time
    unsigned sentKey = 0;
    int gear = -1, upHeld = 0, downHeld = 0, hHeld = 0, inRace = -1; // -1 neutral (at the start)
    for (;;)
    {
        unsigned now = 0;
        for (int i = 0; i < (int)(sizeof switches / sizeof switches[0]); i++)
            if (held(g_scInputs, switches[i].input))
                now |= 1u << (switches[i].code - 0x10000);
        if (wl_input_get(&g_scInputs[SC_BRAKE]) > 4095 / 3)
            now |= 1u << 0x10;
        for (int i = 0; i < (int)(sizeof switches / sizeof switches[0]); i++)
        {
            unsigned bit = 1u << (switches[i].code - 0x10000);
            if (sent == 0xFFFFFFFF || ((now ^ sent) & bit))
                set(switches[i].code, (now & bit) != 0);
        }
        sent = now;
        // the 4 position lever, stepped by the shifts (the gear kept; from neutral, GearUp gives the
        // 1st), or held by Gear1..Gear4 (an H shifter: all released, neutral)
        int up = held(g_scInputs, SC_GEARUP), down = held(g_scInputs, SC_GEARDOWN);
        if (rt_lever_first(&inRace))
            gear = 0;
        if (up && !upHeld && gear < 3)
            gear++;
        if (down && !downHeld && gear > 0)
            gear--;
        int h = -1;
        for (int g = 0; g < 4; g++)
            if (held(g_scInputs, SC_GEAR1 + g))
                h = g;
        if (h >= 0)
            gear = h;
        else if (hHeld)
            gear = -1;
        hHeld = h >= 0;
        upHeld = up, downHeld = down;
        // sent each time as the axes (sent once at the start, the game's own start loses it)
        for (int i = 0; i < 4; i++)
            set(0x10005 + i, i == gear);
        unsigned char k = keypad_key();
        unsigned key = k == KEYPAD_NONE ? 0 : keypadCodes[k];
        if (key != sentKey)
        {
            if (sentKey)
                set(sentKey, 0);
            if (key)
                set(key, 1);
            sentKey = key;
        }
        set(0x10042, 4095); // the full scale, set by the input init removed
        set(0x10020, (unsigned)wl_input_get(&g_scInputs[SC_STEERING]));
        set(0x10021, (unsigned)wl_input_get(&g_scInputs[SC_GAS]));
        set(0x10022, (unsigned)wl_input_get(&g_scInputs[SC_BRAKE]));
        Sleep(4);
    }
}

// Its picture: 1360x768 (0x730F24, its -res1 to -res5760 arguments' choice; its 2D laid out in
// those pixels), drawn in the top left corner of a 1920x1080 device in its -stretch mode (+0xabc2e;
// 3x as wide with its triple screen flag) and presented from there (+0xac7a2, a source rectangle of
// 1360x768). [Display] WIDTH x HEIGHT: its device made at its picture's size (the copy of 0x730F24
// in its display's +0x744, +0x748), then that drawn larger by d3d8to9 (wl_d3d8_render_scale)
static const Site SC_PICTURE_SIZE = {0x730f24, {0x50, 0x05, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00}, 8};
static const Site SC_STRETCH_W = {0x4abc33, {0xf7, 0xd8, 0x1b, 0xc0, 0x25, 0x00, 0x0f, 0x00, 0x00, 0x05, 0x80, 0x07, 0x00, 0x00}, 14};
static const Site SC_STRETCH_H = {0x4abc46, {0xc7, 0x05, 0x3c, 0x03, 0x78, 0x04, 0x38, 0x04, 0x00, 0x00}, 10};

static int g_scResolution; // its sites found: [Display] WIDTH x HEIGHT taken once the settings are read

// Wide screen: [Display] ASPECT_RATIO 16:9 or 21:9 (the menu's aspect ratio); the size drawn at
// that shape, [Display] WIDTH x HEIGHT's (the screen's when not set) with its width made the
// shape's: 16:9, or for 21:9 the size's own when wider than 2.2:1 (3440x1440), else 64:27. 0: not
// wide, w x h left as they are
static int rt_wide_size(int *w, int *h)
{
    char v[32];
    wl_settings_get("Display", "ASPECT_RATIO", "ORIGINAL", v, sizeof v);
    const int aspect = wl_display_aspect_by_name(v);
    if (aspect != WL_ASPECT_16_9 && aspect != WL_ASPECT_21_9)
        return 0;
    if (*w < 320 || *h < 240)
        wl_display_screen_mode(w, h);
    if (*h < 240)
        return 0;
    if (aspect == WL_ASPECT_16_9 ? abs(*w * 9 - *h * 16) * 100 > *h * 16 : *w * 10 < *h * 22)
        *w = (int)((double)*h * (aspect == WL_ASPECT_16_9 ? 16.0 / 9.0 : 64.0 / 27.0) / 2 + 0.5) * 2;
    return 1;
}

// Wide screen's race (d3d8to9_scale.cpp): each game's modes its race is drawn in (its demo's too),
// found by their values at each screen (attract, track choice, upgrades, race, results): 1 the
// race, 2 its start and its end (the track shown before the start, the finish), wide in the frames
// drawing its 3D view
static int fnf_race(void)
{
    // 0 high scores, 4 track choice, 12 loading then the start's countdown, 13 race (from GO), 14 the
    // finish, 15 continue
    const int mode = *(volatile int *)0x5ab0ac;
    return mode == 13 ? 1 : mode == 12 || mode == 14 ? 2 : 0;
}

static int drift_race(void)
{
    // 0 attract, 3 stage choice, 6 and 7 upgrades, 11 loading, 12 race (its countdown too), 13 the
    // finish, 8 continue
    const int mode = *(volatile int *)0x59a3d0;
    return mode == 12 ? 1 : mode == 11 || mode == 13 ? 2 : 0;
}

static int sc_race(void)
{
    // 0 attract, 3 stage choice, 6 upgrades, 12 loading, 13 race (its countdown too), 14 the finish,
    // 8, 15, 16 results and continue
    const int mode = *(volatile int *)0x76f1b4;
    return mode == 13 ? 1 : mode == 12 || mode == 14 ? 2 : 0;
}

static void sc_resolution(void)
{
    const Site *sites[] = {&SC_PICTURE_SIZE, &SC_STRETCH_W, &SC_STRETCH_H};
    g_scResolution = sites_ok(sites, 3);
    if (g_scResolution)
    {
        wl_display_set_internal_supported(1);
        wl_display_set_wide_supported(1); // [Display] ASPECT_RATIO 16:9 and 21:9 (rt_wide_size)
    }
}

// With the settings read (after the patches): its device at its picture's size, drawn larger
static void sc_resolution_settings(void)
{
    int w = wl_settings_get_int("Display", "WIDTH", 0);
    int h = wl_settings_get_int("Display", "HEIGHT", 0);
    const int wide = g_scResolution && rt_wide_size(&w, &h);
    if (!g_scResolution || w < 320 || h < 240)
        return;
    // an argument of its own, " -res..." (not a path that holds it)
    const char *cmd = GetCommandLineA(), *res = cmd;
    while ((res = strstr(res, "-res")) != NULL && res > cmd && res[-1] != ' ' && res[-1] != '\t')
        res += 4;
    if (res)
    {
        wl_log("rawthrills: %s: started with its own -res argument: [Display] WIDTH x HEIGHT not applied", g_title);
        return;
    }
    // mov eax, [esi+0x744]; mov edx, [esi+0x748]; nop; nop; (its mov [0x4780338], eax); mov [0x478033c], edx
    static const unsigned char width[14] = {0x8b, 0x86, 0x44, 0x07, 0x00, 0x00, 0x8b, 0x96, 0x48, 0x07, 0x00, 0x00, 0x90, 0x90};
    static const unsigned char height[10] = {0x89, 0x15, 0x3c, 0x03, 0x78, 0x04, 0x90, 0x90, 0x90, 0x90};
    // (without d3dx9_43.dll the device stays at that size, its picture whole: wl_rs_no_d3dx)
    put(SC_STRETCH_W.va, width, sizeof width, "-stretch device at its picture's size (width)");
    put(SC_STRETCH_H.va, height, sizeof height, "-stretch device at its picture's size (height)");
    wl_d3d8_render_scale(1360, 768, w, h, wide ? sc_race : NULL);
}

static int install_supercars(void)
{
    const Site *sites[] = {&SC_SET_CONTROL, &SC_INPUT_INIT, &SC_BOARD_ON, &SC_BOARD_SEND, &SC_BASE_PATH, &SC_FFB};
    if (!sites_ok(sites, 6))
        return 0;
    put(SC_INPUT_INIT.va, NOPS, 5, "input init (DirectInput, the USB board: not called)");
    put(SC_BOARD_ON.va, RET1, 6, "USB board present");
    static const unsigned char ret = 0xC3;
    put(SC_BOARD_SEND.va, &ret, 1, "USB board's messages (dropped)");
    put(SC_BASE_PATH.va, RET0, 3, "files' base path (left empty)");
    redirect(SC_FFB.va, (void *)sc_force, "force board's force");
    sc_resolution();
    wl_d3d8_picture_fixes();
    if (wl_hook_code(at(SC_SET_CONTROL.va), (void *)sc_set_control, (void **)&oScSet, "SetControl (its lights, to the outputs)"))
        lamps_declare(SC_LAMP_LIST, 16, WL_N("la carte H2O USB, SetControl (lumières)"));
    CloseHandle(CreateThread(NULL, 0, sc_thread, NULL, 0, NULL));
    wl_inputs_set_table(g_scInputs, SC_COUNT);
    wl_game_set_boards("Controls on Raw Thrills H2O USB board (the game's SetControl called)",
                       "Motor board: the wheel's motor by the parallel port (its force played)");
    return 1;
}

// ------------------------------------------------------------------------------
// SetControl without a board: Winter X Games SnoCross (2022 build 1.58)
// ------------------------------------------------------------------------------
//
// The game's own path without a board ("No I/O Board found"), its input init removed and its
// SetControl fed as SuperCars'. The dump's protection traps undone, its board missing reboot and
// displays removed. The handlebar's force the race computes read every poll.

enum
{
    SX_HANDLEBAR,
    SX_THROTTLE,
    SX_BRAKE,
    SX_COIN,
    SX_START,
    SX_SERVICE,
    SX_TEST,
    SX_VIEW,     // 0x10001 (its switch test's VIEW; windowsarcadeloader has it 0x10004)
    SX_SNOWBALL, // 0x10004 (its switch test's SNOWBALL)
    SX_NITRO,    // START
    SX_BILL,
    SX_VOLUP,
    SX_VOLDOWN,
    SX_COUNT
};

static WlInput g_sxInputs[SX_COUNT] = {
    {"Handlebar", "P1_Steer", WL_INPUT_AXIS, 0, 4095, 2048},
    {"Throttle", "P1_Gas", WL_INPUT_ANALOG, 1, 4095, 1},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 1, 4095, 1},
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0},
    {"Start", "P1_Start", WL_INPUT_SWITCH, 0, 1, 0},
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},
    {"View", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"Snowballs", "Action", WL_INPUT_SWITCH, 0, 1, 0},
    {"Nitro", "Nitro", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bill", "Overtake", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeUp", "VolumeUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeDown", "VolumeDown", WL_INPUT_SWITCH, 0, 1, 0},
};

static const Site SX_SET_CONTROL = {0x4cad20, {0x8b, 0x44, 0x24, 0x04, 0xa9, 0x00, 0x00, 0x01, 0x00}, 9};
static const Site SX_INPUT_INIT = {0x4157af, {0xe8, 0x7c, 0x5c, 0x0b, 0x00}, 5};
static const Site SX_BASE_PATH = {0x4befc0, {0x8b, 0x44, 0x24, 0x04, 0x85, 0xc0, 0x57}, 7};
static const unsigned SX_FORCE = 0x99ab6c; // the handlebar's force (0x46d170), -1.2401..1.2401, > 0 left
static const float SX_FORCE_MAX = 1.2401f;
// Its menu's Wheel Test (+0xb1b0b) sends its own forces to the board, +1 for 2 s ("Turning Wheel Left"), then -1:
// its step, 0 out of the test, 1 to the left, 2 stopped, 3 to the right, 4 stopped
static const unsigned SX_WHEEL_TEST = 0x9a7994;

static const Fix SX_FIXES[] = {
    // the protection's traps: the C runtime's heap check made fatal, a jmp $ once a counter
    // reaches 2, a feature check (made 1)
    {{0x76df3d, {0x90, 0x90}, 2}, {0x75, 0x0d}, 2},
    {{0x470de0, {0xeb, 0xfe}, 2}, {0x90, 0x90}, 2},
    {{0x7783ad, {0x83, 0xe0, 0x01}, 3}, {0x31, 0xc0, 0x40}, 3},
    // the cabinet mode (USB restarts, reboots on board errors) not set, a graphics crash skipped
    {{0x46c7b0, {0x83, 0x0d, 0xa0, 0x90, 0x9b, 0x00, 0x01}, 7}, {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90}, 7},
    {{0x4c7fdb, {0x74, 0x25}, 2}, {0x90, 0x90}, 2},
    {{0x4c7fe2, {0x74}, 1}, {0xeb}, 1},
    // no board: the I/O init taken as a success, the reboot made its final idle loop, the "I/O
    // BOARD MISSING" displays and the force board's init returning at once
    {{0x471499, {0x0f, 0x85, 0x99, 0x00, 0x00, 0x00}, 6}, {0xe9, 0x9a, 0x00, 0x00, 0x00, 0x90}, 6},
    {{0x46f6d0, {0x83, 0xec, 0x14, 0x56, 0x6a, 0x03}, 6}, {0xe9, 0xcb, 0x00, 0x00, 0x00, 0x90}, 6},
    {{0x46d020, {0x51}, 1}, {0xc3}, 1},
    {{0x46caf0, {0x83, 0xec, 0x08}, 3}, {0xc3, 0x90, 0x90}, 3},
    {{0x46ffe0, {0xd9, 0xee}, 2}, {0xc3, 0x90}, 2},
    // the PC keyboard's developer keys: Space ends the game (made Escape), the Escape box not shown
    {{0x477327, {0x6a, 0x39}, 2}, {0x6a, 0x01}, 2},
    {{0x476999, {0xe8, 0x82, 0xe3, 0xff, 0xff}, 5}, {0x90, 0x90, 0x90, 0x90, 0x90}, 5},
};

static DWORD WINAPI sx_thread(void *)
{
    SetControlFn set = (SetControlFn)at(SX_SET_CONTROL.va);
    static const struct
    {
        int input;
        unsigned code;
    } switches[] = {{SX_START, 0x10000}, {SX_NITRO, 0x10000}, {SX_VIEW, 0x10001}, {SX_SNOWBALL, 0x10004},
                    {SX_COIN, 0x10009}, {SX_TEST, 0x1000b}, {SX_SERVICE, 0x1000c}, {SX_BILL, 0x1000d},
                    {SX_VOLUP, 0x1000e}, {SX_VOLDOWN, 0x1000f}};
    static const unsigned keypadCodes[12] = {0x10081, 0x10082, 0x10083, 0x10084, 0x10085, 0x10086, 0x10087, 0x10088, 0x10089, 0x1008a, 0x10080, 0x1008b};
    unsigned forceVa = (unsigned)(size_t)at(SX_FORCE);
    unsigned testVa = (unsigned)(size_t)at(SX_WHEEL_TEST);
    unsigned sent = 0, used = 0, sentKey = 0;
    int first = 1;
    for (int i = 0; i < (int)(sizeof switches / sizeof switches[0]); i++)
        used |= 1u << (switches[i].code - 0x10000);
    for (;;)
    {
        unsigned test = read_u32(testVa);
        force(test == 0 || test > 4 ? read_float(forceVa) / SX_FORCE_MAX : test == 1 ? 1 : test == 3 ? -1 : 0);
        unsigned now = 0;
        for (int i = 0; i < (int)(sizeof switches / sizeof switches[0]); i++)
            if (held(g_sxInputs, switches[i].input))
                now |= 1u << (switches[i].code - 0x10000);
        for (unsigned n = 0; n < 0x10; n++)
        {
            unsigned bit = 1u << n;
            if ((used & bit) && (first || ((now ^ sent) & bit)))
                set(0x10000 + n, (now & bit) != 0);
        }
        sent = now, first = 0;
        unsigned char k = keypad_key();
        unsigned key = k == KEYPAD_NONE ? 0 : keypadCodes[k];
        if (key != sentKey)
        {
            if (sentKey)
                set(sentKey, 0);
            if (key)
                set(key, 1);
            sentKey = key;
        }
        set(0x10020, (unsigned)wl_input_get(&g_sxInputs[SX_HANDLEBAR]));
        set(0x10021, (unsigned)wl_input_get(&g_sxInputs[SX_THROTTLE]));
        set(0x10022, (unsigned)wl_input_get(&g_sxInputs[SX_BRAKE]));
        Sleep(4);
    }
}

// SnoCross, SuperCars and Super Bikes 2 pause their controls when their window loses the
// keyboard's focus (their window procedure: SnoCross's +0x414a20, WM_KILLFOCUS sets +0x8f0e08 and
// shows the cursor, WM_SETFOCUS takes them back): a cabinet of a link on one PC whose window is
// not in front never starts nor joins a game (its attract and its "JOIN IN NOW!" keep their
// START). WM_KILLFOCUS goes to the default case (index 5 of the messages' table), as KEEP_ACTIVE
// keeps a game's window active (display.cpp)
static const Site SX_FOCUS_TABLE = {0x414be8, {0x00, 0x01, 0x05, 0x01, 0x05, 0x02, 0x03, 0x05}, 8};
static const Site SC_FOCUS_TABLE = {0x473118, {0x00, 0x01, 0x05, 0x01, 0x05, 0x02, 0x03, 0x05}, 8};
static const Site SB2_FOCUS_TABLE = {0x4115b8, {0x00, 0x01, 0x05, 0x01, 0x05, 0x02, 0x03, 0x05}, 8};

static void focus_kept(const Site *table)
{
    static const unsigned char toDefault = 0x05;
    if (site_ok(table))
        put(table->va + 6, &toDefault, 1, "pause at the loss of its window's focus (WM_KILLFOCUS: not taken)");
}

static int install_snocross(void)
{
    const Site *sites[] = {&SX_SET_CONTROL, &SX_INPUT_INIT, &SX_BASE_PATH};
    if (!sites_ok(sites, 3) || !apply_fixes(SX_FIXES, (int)(sizeof SX_FIXES / sizeof SX_FIXES[0]), "fix (protection trap, no board)"))
        return 0;
    put(SX_INPUT_INIT.va, NOPS, 5, "input init (DirectInput, the USB board: not called)");
    put(SX_BASE_PATH.va, RET0, 3, "files' base path (left empty)");
    focus_kept(&SX_FOCUS_TABLE);
    CloseHandle(CreateThread(NULL, 0, sx_thread, NULL, 0, NULL));
    wl_inputs_set_table(g_sxInputs, SX_COUNT);
    wl_game_set_boards("Controls on Raw Thrills H2O USB board (the game's SetControl called, no board found)",
                       "Motor board: the handlebar's force read from the game");
    return 1;
}

// ------------------------------------------------------------------------------
// Super Bikes 2: the board's inputs in the game's keyboard and analog tables
// ------------------------------------------------------------------------------

enum
{
    SB_STEERING,
    SB_GAS,
    SB_BRAKE,
    SB_COIN,
    SB_START,
    SB_SERVICE,
    SB_TEST,
    SB_VIEW,
    SB_TUNES,
    SB_SHIFT,
    SB_SHIFTDOWN,
    SB_BRAKESWITCH,
    SB_VOLUP,
    SB_VOLDOWN,
    SB_COUNT
};

static WlInput g_sb2Inputs[SB_COUNT] = {
    {"Steering", "P1_Steer", WL_INPUT_AXIS, 0, 255, 128},
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 1, 255, 1},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 1, 255, 1},
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0},
    {"Start", "P1_Start", WL_INPUT_SWITCH, 0, 1, 0},
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},
    {"View", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"Tunes", "MusicUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"GearUp", "GearUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"GearDown", "GearDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Handbrake", "Handbrake", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeUp", "VolumeUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeDown", "VolumeDown", WL_INPUT_SWITCH, 0, 1, 0},
};

static const unsigned SB2_KEYS = 0x8901438;   // a byte per code & 0xFF: bit 0 held, bit 1 pressed once (cleared by its read)
static const unsigned SB2_ANALOG = 0x8901548; // a dword per code & 0xFF
static const Site SB2_INPUT_POLL = {0x4bb6b0, {0x51, 0xe8, 0x7a, 0x5a, 0xf4, 0xff, 0x85, 0xc0}, 8};

static const Fix SB2_FIXES[] = {
    // the input init (DirectInput's keyboard and mouse, the board): removed
    {{0x4126bf, {0xe8, 0x5c, 0x9b, 0x0a, 0x00}, 5}, {0x90, 0x90, 0x90, 0x90, 0x90}, 5},
    // the files' base path left empty
    {{0x4aa8a0, {0x8b, 0x44, 0x24, 0x04, 0x85, 0xc0, 0x57}, 7}, {0x33, 0xc0, 0xc3}, 3},
    // the back buffer's format kept (R5G6B5 crashes)
    {{0x4b7bd2, {0x74, 0x0f}, 2}, {0xeb, 0x0f}, 2},
    // the developer key Space ends the race: an unmapped key instead
    {{0x471a81, {0x6a, 0x39}, 2}, {0x6a, 0x7f}, 2},
    // no error box on close, no Watson, no Escape box
    {{0x411c02, {0x74, 0x12}, 2}, {0xeb, 0x12}, 2},
    {{0x529e62, {0x75, 0x1d}, 2}, {0x90, 0x90}, 2},
    {{0x4714da, {0xe8, 0x81, 0xcd, 0xff, 0xff}, 5}, {0x90, 0x90, 0x90, 0x90, 0x90}, 5},
    // the volume buttons only move through the service menu: outside it they do not change the
    // game's volume (+0x6ac4a: VOLUME DOWN, then UP, pressed or held, the volume change +0x7fa60;
    // jumped over to its next input, SERVICE; the volume is Windows')
    {{0x46ac4a, {0x68, 0x0f, 0x00, 0x01, 0x00}, 5}, {0xe9, 0x95, 0x01, 0x00, 0x00}, 5},
    // its lights' update each frame (+0x6d377, +0x6d37c) without its I/O board's check (0x10040,
    // that board's status): their values sent to the network outputs (sb2_led_update); the same
    // check again at the start of the attract's and race's lights (+0x8f80, the game mode's)
    {{0x46d360, {0x83, 0xf8, 0x01, 0x75, 0x1c}, 5}, {0x83, 0xf8, 0x01, 0x90, 0x90}, 5},
    {{0x408f97, {0x3b, 0xc6, 0x0f, 0x85, 0x25, 0x05, 0x00, 0x00}, 8}, {0x3b, 0xc6, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90}, 8},
};

static unsigned char g_sb2Held[256];
// Its lights (its "Light Test", Diagnostics): SetControl (+0xbbc10) 0x10048 a mask of 16 lights,
// 0x1004a a light's brightness (its number << 16 | 0..0xFFF); and four LED bars of its serial LED
// board, one bit per LED (command 'r', 0x72, of LedDisplay_Update): the speedometer's 48 LEDs
// (0x890657c, its Speedo Cycle and the race's speed), the brake light's 32 (0x8906578, LampFX 1),
// the tailpipes' 16 and 16 (0x8906570, 0x8906574, LampFX 2 and 3). All sent at each frame by
// LedDisplay_Update (+0xee890): that board absent, the game's update stops for good after its
// first failure (0x8e2b8c 2, "disconnected"): the update taken here, the lights sent to the network
// outputs (RawLamps: lamp0..lamp15 the mask's lights lit, lamp16..lamp19 the bars with an LED lit;
// as values, the lights' brightness and the bars' share of LEDs lit, 0-255; LampStart...: a light
// from half its brightness on, so that a fading one flashes, a bar with an LED lit)
static volatile LONG g_sb2LightMask, g_sb2Bright[16];
static int g_sb2Value = -1, g_sb2Lit[16]; // the values' numbers; g_sb2Lit's: the named lights only
static const char *const g_sb2ValueNames[20] = {"start_lamp", "light1",    "view_lamp", "light3", "plate", "tunes_lamp", "leader",
                                                "top1",       "top2",      "top3",      "dash1",  "sub1",  "sub2",       "sub3",
                                                "dash2",      "dash3",     "speedo",    "brake",  "tailpipe1", "tailpipe2"};
static const char *const g_sb2LampOutputs[20] = {"LampStart", NULL,        "LampView1", NULL,        "LampPlate", "LampTunes",  "LampLeader",
                                                "LampTop1",  "LampTop2",  "LampTop3",  "LampDash1", "LampSub1",  "LampSub2",   "LampSub3",
                                                "LampDash2", "LampDash3", "LampSpeedo", "LampBrake", "LampTailpipe1", "LampTailpipe2"};
static const struct
{
    unsigned va;
    int leds;
} g_sb2Bars[4] = {{0x890657c, 48}, {0x8906578, 32}, {0x8906570, 16}, {0x8906574, 16}};

static void(__cdecl *oSb2Set)(unsigned, unsigned);
static void __cdecl sb2_set_control(unsigned code, unsigned value)
{
    if (code == 0x10048)
        InterlockedExchange(&g_sb2LightMask, (LONG)(value & 0xffff));
    else if (code == 0x1004a)
        InterlockedExchange(&g_sb2Bright[(value >> 16) & 15], (LONG)(value & 0xfff));
    oSb2Set(code, value);
}

static int __cdecl sb2_led_update(void)
{
    unsigned bits = 0;
    for (int i = 0; i < 16; i++)
    {
        int lit = (g_sb2LightMask >> i & 1) && g_sb2Bright[i] > 0;
        if (lit)
            bits |= 1u << i;
        if (g_sb2Value >= 0)
        {
            int bright = lit ? (int)(g_sb2Bright[i] >> 4) : 0;
            wl_outputs_value(g_sb2Value + i, bright);
            if (g_sb2LampOutputs[i])
                wl_outputs_value(g_sb2Lit[i], bright >= 128);
        }
    }
    for (int i = 0; i < 4; i++)
    {
        const unsigned char *led = (const unsigned char *)at(g_sb2Bars[i].va);
        int on = 0;
        for (int n = 0; n < g_sb2Bars[i].leds; n++)
            on += led[n >> 3] >> (n & 7) & 1;
        if (on)
            bits |= 1u << (16 + i);
        if (g_sb2Value >= 0)
            wl_outputs_value(g_sb2Value + 16 + i, on * 255 / g_sb2Bars[i].leds);
    }
    wl_outputs_lamps(bits, 20);
    return 1;
}

static void sb2_declare_lights(void)
{
    static const char *const lamps[20] = {WL_N("Lampe du bouton START"), WL_N("Lumière 1 (non vue au test)"), WL_N("Lampe du bouton VIEW"),
                                          WL_N("Lumière 3 (non vue au test)"), WL_N("Plaque (Plate)"), WL_N("Lampe du bouton TUNES"),
                                          WL_N("Leader"), WL_N("Haut (Top) 1"), WL_N("Haut (Top) 2"), WL_N("Haut (Top) 3"),
                                          WL_N("Tableau de bord (Dash) 1"), WL_N("Caisson (Subwoofer) 1"), WL_N("Caisson (Subwoofer) 2"),
                                          WL_N("Caisson (Subwoofer) 3"), WL_N("Tableau de bord (Dash) 2"), WL_N("Tableau de bord (Dash) 3"),
                                          WL_N("Compteur (Speedo, 48 LED)"), WL_N("Feu de frein (Brake, 32 LED)"),
                                          WL_N("Échappement (Tailpipe) 1, 16 LED"), WL_N("Échappement (Tailpipe) 2, 16 LED")};
    static const char *names[20];
    for (int i = 0; i < 20; i++)
        names[i] = wl_tr(lamps[i]);
    wl_outputs_name_lamps(WL_N("la carte LED série (LedDisplay)"), names, 20);
    static const char *bars[20]; // the lights' own names have their own values below
    for (int i = 16; i < 20; i++)
        bars[i] = g_sb2LampOutputs[i];
    wl_outputs_lamp_outputs(bars, 20);
    for (int i = 0; i < 16; i++)
        if (g_sb2LampOutputs[i])
            g_sb2Lit[i] = wl_outputs_declare_value(g_sb2LampOutputs[i], "bit (0/1)", names[i]);
    for (int i = 0; i < 20; i++)
    {
        int n = wl_outputs_declare_value(g_sb2ValueNames[i], i < 16 ? wl_tr("intensité (0-255)") : wl_tr("part des LED allumées (0-255)"), names[i]);
        if (!i)
            g_sb2Value = n;
    }
}

// The game's input poll (its main loop and its test menus): windowsloader's inputs written in its tables, on
// the game's thread, before the game reads them (its press flags then cleared without a race)
static void __cdecl sb2_poll(void)
{
    static const struct
    {
        int input;
        unsigned char key;
    } keys[] = {{SB_START, 0x00}, {SB_START, 0x39}, // START also the developer Space, to leave the attract mode
                {SB_VIEW, 0x01},  {SB_TUNES, 0x04},   {SB_SHIFT, 0x05}, {SB_SHIFTDOWN, 0xd0}, {SB_COIN, 0x09},  {SB_TEST, 0x0b},
                {SB_SERVICE, 0x0c}, {SB_VOLUP, 0x0e}, {SB_VOLDOWN, 0x0f}, {SB_BRAKESWITCH, 0x10}};
    static const unsigned char keypad[12] = {0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x80, 0x8b};
    unsigned char down[256] = {0};
    for (int i = 0; i < (int)(sizeof keys / sizeof keys[0]); i++)
        if (held(g_sb2Inputs, keys[i].input))
            down[keys[i].key] = 1;
    if (*(volatile unsigned *)at(0x8e2b8c) == 2) // its serial LED board "disconnected" (absent): connected
        *(volatile unsigned *)at(0x8e2b8c) = 1;
    // In its service menu (its game mode 6, 0x8e2b48) the lever moves through it, pulled back
    // (GearUp) down as VOL -, pushed (GearDown) up as VOL +, instead of shifting
    if (*(volatile unsigned *)at(0x8e2b48) == 6)
    {
        down[0x0f] |= down[0x05];
        down[0x0e] |= down[0xd0];
        down[0x05] = down[0xd0] = 0;
    }
    int brake = wl_input_get(&g_sb2Inputs[SB_BRAKE]);
    if (brake > 255 / 3)
        down[0x10] = 1;
    unsigned char k = keypad_key();
    if (k != KEYPAD_NONE)
        down[keypad[k]] = 1;
    volatile unsigned char *table = at(SB2_KEYS);
    for (int i = 0; i < 256; i++)
        if (down[i] || g_sb2Held[i])
        {
            unsigned char v = table[i];
            v = down[i] ? (unsigned char)(v | 1 | (g_sb2Held[i] ? 0 : 2)) : (unsigned char)(v & ~1);
            table[i] = v;
            g_sb2Held[i] = down[i];
        }
    volatile unsigned *analog = (volatile unsigned *)at(SB2_ANALOG);
    analog[0x42] = 255; // the full scale, set by the input init removed
    analog[0x20] = (unsigned)wl_input_get(&g_sb2Inputs[SB_STEERING]);
    analog[0x21] = (unsigned)wl_input_get(&g_sb2Inputs[SB_GAS]);
    analog[0x22] = (unsigned)brake;
}

static int install_superbikes2(void)
{
    const Site *sites[] = {&SB2_INPUT_POLL};
    if (!sites_ok(sites, 1) || !apply_fixes(SB2_FIXES, (int)(sizeof SB2_FIXES / sizeof SB2_FIXES[0]), "fix"))
        return 0;
    redirect(SB2_INPUT_POLL.va, (void *)sb2_poll, "input poll (the board's inputs in its tables)");
    wl_hook_code(at(0x4bbc10), (void *)sb2_set_control, (void **)&oSb2Set, "SetControl (its lights)");
    redirect(0x4ee890, (void *)sb2_led_update, "LedDisplay_Update (its lights, the serial LED board absent)");
    sb2_declare_lights();
    wl_inputs_set_table(g_sb2Inputs, SB_COUNT);
    wl_game_set_boards("Controls on Raw Thrills H2O USB board (written in the game's input tables)", NULL);
    return 1;
}

// ------------------------------------------------------------------------------
// Dirty Drivin': its developer keyboard driven
// ------------------------------------------------------------------------------

enum
{
    DD_STEERING,
    DD_GAS,
    DD_BRAKE,
    DD_COIN,
    DD_START,
    DD_SERVICE,
    DD_TEST,
    DD_VIEW,
    DD_CRANK,
    DD_VOLUP,
    DD_VOLDOWN,
    DD_CARD,
    DD_GEARUP,   // the shift lever: the crank pulled back, in the service menu its down (pulled back) and up
    DD_GEARDOWN,
    DD_COUNT
};

static WlInput g_ddInputs[DD_COUNT] = {
    {"Steering", "P1_Steer", WL_INPUT_AXIS, -1000, 1000, 0},
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 0, 1000, 0},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 0, 1000, 0},
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0},
    {"Start", "P1_Start", WL_INPUT_SWITCH, 0, 1, 0},
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},
    {"View", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"Crank", "Nitro", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeUp", "VolumeUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeDown", "VolumeDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Card", "P1_Card", WL_INPUT_SWITCH, 0, 1, 0},
    {"ShiftUp", "GearUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"ShiftDown", "GearDown", WL_INPUT_SWITCH, 0, 1, 0},
};

static const Fix DD_FIXES[] = {
    // the cabinet hardware's init result not looked at
    {{0x403b00, {0x75, 0x3b}, 2}, {0xeb, 0x3b}, 2},
    {{0x465447, {0x8b, 0x54, 0x24, 0x10}, 4}, {0xeb, 0x0b, 0x90, 0x90}, 4},
    // no endless wait on a missing device (jmp $)
    {{0x4bc9e8, {0x75, 0x08}, 2}, {0xeb, 0x08}, 2},
    {{0x5b5bf5, {0x74, 0x1c}, 2}, {0x90, 0x90}, 2},
    {{0x639b5c, {0x75, 0x2a}, 2}, {0xeb, 0x2a}, 2},
    {{0x6f236e, {0x8b, 0x46, 0x10}, 3}, {0x90, 0x90, 0x90}, 3},
    {{0x6fb88f, {0x75, 0x07}, 2}, {0x90, 0x90}, 2},
    // the volume buttons only move through the service menu: outside it they do not change the
    // game's volume (its volume bar, +0x47060, left at once; the volume is Windows')
    {{0x44707f, {0x83, 0x3d, 0x88, 0xc3, 0x98, 0x00, 0x00}, 7}, {0xe9, 0x2e, 0x02, 0x00, 0x00, 0x90, 0x90}, 7},
    // the developer keyboard's throttle and steering ramps: the floats are windowsloader's
    {{0x4514bb, {0xd9, 0x44, 0x24, 0x08}, 4}, {0x90, 0x90, 0x90, 0x90}, 4},
    {{0x4514c0, {0xd9, 0x5f, 0x48}, 3}, {0x90, 0x90, 0x90}, 3},
    {{0x45159a, {0xd9, 0x04, 0x24, 0xd9, 0x59, 0x4c}, 6}, {0x90, 0x90, 0x90, 0x90, 0x90, 0x90}, 6},
    {{0x4515ac, {0xd9, 0x04, 0x24, 0xd9, 0x59, 0x4c}, 6}, {0x90, 0x90, 0x90, 0x90, 0x90, 0x90}, 6},
};

// The developer keyboard's brake in its table of functions (0x451610, always 0)
static const Site DD_BRAKE_SLOT = {0x74413c, {0x10, 0x16, 0x45, 0x00}, 4};
// The player's auto gas (thiscall, once per frame): full gas by itself after 10 s of gas under half,
// until 4 s of gas over half (the operator's AutoGas settings)
static const Site DD_AUTO_GAS = {0x4aa620, {0x51, 0x33, 0xd2, 0x39, 0x15, 0x70, 0xfd, 0x96, 0x00, 0x75, 0x16}, 11};
// Of the player: the brake read this frame (0..1), the auto gas on, the seconds counted for it
static const unsigned DD_PLAYER_BRAKE = 0x1288, DD_PLAYER_AUTO_GAS = 0x129c, DD_PLAYER_AUTO_GAS_TIME = 0x12a4;

static const unsigned DD_THROTTLE = 0x8ad0f8, DD_STEER = 0x8ad0fc; // the developer keyboard's floats
static const unsigned DD_COIN_CALLBACK = 0x41eef0;                          // the coin board's callback, cdecl(0 coin 1, 1 coin 2, 2 bill)
static const unsigned DD_LATCHES = 0x98c490;                        // test, service, volume up, volume down
// The game's thread gives the wheel's force here every 4 ms, complete (thiscall, ret 4; > 0 to the left):
// taken earlier, it lacks the vibrations, the turn round of a mirrored track, and the gain, without which
// the wheel jerks at the race's start (the operator's strength, 1 at the factory's 80 %, brought in over
// 3 s there)
static const Site DD_WHEEL_FORCE = {0x5a52f0, {0x83, 0xec, 0x0c, 0x83, 0xb9, 0xb8, 0x04, 0x00, 0x00, 0x00}, 10};
// Of this thread: the vibrations' sum and the force (> 0 to the right) before the gain, the gain; the
// picture's flags (0x200 mirrored)
static const unsigned DD_VIBRATIONS = 0x8875bc, DD_FORCE = 0x88735c, DD_GAIN = 0x887358, DD_PICTURE = 0x99e0c8;

static volatile LONG g_ddKeyState; // bit 0 Space (START, the crank), bit 1 V (VIEW)
static volatile float g_ddBrake;   // 0..1
static volatile LONG g_ddAutoGas;  // AUTO_GAS
static volatile LONG g_ddRumble = 100; // FFB_RUMBLE, %
static void(__fastcall *oDdAutoGas)(unsigned char *player, void *);

// Thiscall, ret 4: the argument tells the calibrated value from the raw one, the same here
static float __fastcall dd_brake(void *, void *, int)
{
    return g_ddBrake;
}

// The auto gas has priority over the brake in the game, which never had both: a truck braked on
// purpose would leave at full gas after 10 s
static void __fastcall dd_auto_gas(unsigned char *player, void *edx)
{
    if (g_ddAutoGas && *(float *)(player + DD_PLAYER_BRAKE) <= 0)
    {
        oDdAutoGas(player, edx);
        return;
    }
    *(int *)(player + DD_PLAYER_AUTO_GAS) = 0;
    *(float *)(player + DD_PLAYER_AUTO_GAS_TIME) = 0;
}

static void(__fastcall *oDdWheelForce)(void *board, void *, float f);

// The vibrations told apart from the rest, for FFB_RUMBLE and FFB_GAIN_SINE to set them alone. Neither is made from f,
// which the game holds to -1..1: the part cut from a vibration would come back in the force, reversed
static void __fastcall dd_wheel_force(void *board, void *edx, float f)
{
    oDdWheelForce(board, edx, f);
    double gain = *(volatile float *)at(DD_GAIN);
    if (*(volatile unsigned *)at(DD_PICTURE) & 0x200)
        gain = -gain;
    double vibration = *(volatile float *)at(DD_VIBRATIONS) * gain, constant = -*(volatile float *)at(DD_FORCE) * gain;
    if (constant != constant || vibration != vibration)
        constant = 0, vibration = 0;
    static float last;
    static int told, toldVibration;
    if (f != last && f != 0 && told < 5 && ++told)
        wl_log("rawthrills: %s: the wheel's force %.3f (> 0 to the left)", g_title, f);
    if (vibration != 0 && !toldVibration && ++toldVibration)
        wl_log("rawthrills: %s: the wheel's first vibration %.3f", g_title, vibration);
    last = f;
    wl_ffb_set_parts(constant, 0, 0, vibration * g_ddRumble / 100.0);
}

static void dd_auto_gas_option(const char *value)
{
    g_ddAutoGas = wl_parse_bool(value, 0);
}

static void dd_rumble_option(const char *value)
{
    int percent = atoi(value);
    g_ddRumble = percent < 0 ? 0 : percent > 200 ? 200 : percent;
}

// The screen shown (0x888df8, an object whose second virtual function gives its kind: mov eax, kind;
// ret): 2 its service menu
static int dd_in_service_menu(void)
{
    __try
    {
        void *screen = *(void *volatile *)at(0x888df8);
        if (!screen)
            return 0;
        const unsigned char *f = (const unsigned char *)(*(void ***)screen)[1];
        return f[0] == 0xB8 && f[5] == 0xC3 && *(const int *)(f + 1) == 2;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return 0; // a screen just gone
    }
}

// The game's keys: Space and V from windowsloader's inputs, the numeric keypad as the cabinet's, every
// other key up (the PC's keyboard does not drive the game), for the game's calls
static SHORT WINAPI dd_get_async_key_state(int vk)
{
    if (!wl_is_system_caller(WL_CALLER))
    {
        if (vk == VK_SPACE)
            return g_ddKeyState & 1 ? (SHORT)0x8000 : 0;
        if (vk == 'V')
            return g_ddKeyState & 2 ? (SHORT)0x8000 : 0;
        // the cabinet's keypad is the PC's numeric keypad, as the other Raw Thrills games': its
        // table (0x7bb334: 1-9, *, 0, #) reads # as the keypad's / (VK_DIVIDE), also given by + and
        // Enter as for the others; every other key reads up
        // the Aime card's PIN (rtprofiles.cpp): its key down
        char typed = wl_rtprofiles_key();
        if (typed && vk == (typed == '#' ? VK_DIVIDE : typed == '*' ? VK_MULTIPLY : VK_NUMPAD0 + typed - '0'))
            return (SHORT)0x8000;
        if (vk == VK_DIVIDE)
            return (SHORT)(oGetAsyncKeyState(VK_DIVIDE) | oGetAsyncKeyState(VK_ADD) | oGetAsyncKeyState(VK_RETURN));
        if ((vk >= VK_NUMPAD0 && vk <= VK_DIVIDE) || vk == VK_RETURN)
            return oGetAsyncKeyState(vk);
        return 0;
    }
    return oGetAsyncKeyState(vk);
}

// Its cabinet's lights, worked out each frame without their boards: 16 intensities (0 to 4095), then
// five lights on (0) or off (1). Not their mask (0x9a2000), cleared before it is made: a light on would be
// seen off now and then. By the names of its Cabinet Light Test, which shows the View Button after
// Base; it has no Start light. Checked before they are read: the code that writes them
static const Site DD_LIGHTS = {0x46e490, {0x83, 0xec, 0x08, 0x53, 0x55, 0x8b, 0x6c, 0x24, 0x14, 0x56, 0x57, 0x33, 0xdb, 0x8d, 0x7d, 0x1c}, 16};
static const unsigned DD_LIGHT_LEVELS = 0x9a2050, DD_LIGHT_OFF = 0x9a200c;
static const unsigned DD_BOARDS = 0x9a1f70; // the boards' object, empty until made: every light would be on
static const int DD_LIGHT_COUNT = 21, DD_LEVEL_COUNT = 16;
// The fog lights have an intensity of the operator's, down to 0: on at any
static const RtLamp DD_LAMP_LIST[] = {
    {0x1, "LampLeft1", "brightLeft1", WL_N("Témoin de gauche 1 (Left Indicator 1)")},
    {0x2, "LampLeft2", "brightLeft2", WL_N("Témoin de gauche 2 (Left Indicator 2)")},
    {0x4, "LampLeft3", "brightLeft3", WL_N("Témoin de gauche 3 (Left Indicator 3)")},
    {0x8, "LampLeft4", "brightLeft4", WL_N("Témoin de gauche 4 (Left Indicator 4)")},
    {0x10, "LampRight1", "brightRight1", WL_N("Témoin de droite 1 (Right Indicator 1)")},
    {0x20, "LampRight2", "brightRight2", WL_N("Témoin de droite 2 (Right Indicator 2)")},
    {0x40, "LampRight3", "brightRight3", WL_N("Témoin de droite 3 (Right Indicator 3)")},
    {0x80, "LampRight4", "brightRight4", WL_N("Témoin de droite 4 (Right Indicator 4)")},
    {0x100, "LampFog1", "brightFog1", WL_N("Antibrouillard 1 (Fog Light 1)"), true},
    {0x200, "LampFog2", "brightFog2", WL_N("Antibrouillard 2 (Fog Light 2)"), true},
    {0x400, "LampFog3", "brightFog3", WL_N("Antibrouillard 3 (Fog Light 3)"), true},
    {0x800, "LampFog4", "brightFog4", WL_N("Antibrouillard 4 (Fog Light 4)"), true},
    {0x1000, "LampSpeaker1", "brightSpeaker1", WL_N("Haut-parleur 1 (Speaker 1)")},
    {0x2000, "LampSpeaker2", "brightSpeaker2", WL_N("Haut-parleur 2 (Speaker 2)")},
    {0x4000, "LampSpeaker3", "brightSpeaker3", WL_N("Haut-parleur 3 (Speaker 3)")},
    {0x8000, "LampLargeDials", "brightLargeDials", WL_N("Grands cadrans (Large Dials)")},
    {0x10000, "LampView1", NULL, WL_N("Bouton VIEW (View Button)")},
    {0x20000, "LampSmallDialR", NULL, WL_N("Petit cadran de droite (Small Dial R)")},
    {0x40000, "LampSmallDialL", NULL, WL_N("Petit cadran de gauche (Small Dial L)")},
    {0x80000, "LampBase", NULL, WL_N("Socle (Base)")},
    {0x100000, "LampExtra", NULL, WL_N("Supplémentaire (Extra)")}};
static bool g_ddLights;

static void dd_lights()
{
    // the board's channel of each light
    static const unsigned char level[DD_LEVEL_COUNT] = {0, 1, 2, 3, 4, 5, 6, 7, 14, 8, 9, 15, 10, 11, 12, 13};
    if (!*(void *volatile *)at(DD_BOARDS))
        return;
    int bright[DD_LIGHT_COUNT];
    for (int i = 0; i < DD_LIGHT_COUNT; i++)
    {
        if (i >= DD_LEVEL_COUNT)
        {
            bright[i] = *(volatile int *)at(DD_LIGHT_OFF + (i - DD_LEVEL_COUNT) * 4) ? 0 : 255;
            continue;
        }
        int v = *(volatile int *)at(DD_LIGHT_LEVELS + level[i] * 4);
        bright[i] = v <= 0 ? 0 : v > 255 * 16 ? 255 : (v + 15) / 16; // upwards: the light test's half is 2047
    }
    lamps_set((1u << DD_LIGHT_COUNT) - 1, bright);
}

static DWORD WINAPI dd_thread(void *)
{
    void(__cdecl * coin)(unsigned) = (void(__cdecl *)(unsigned))at(DD_COIN_CALLBACK);
    int coinHeld = 0;
    for (;;)
    {
        int c = held(g_ddInputs, DD_COIN);
        if (c && !coinHeld)
            coin(0);
        coinHeld = c;
        // the lever: pulled back (GearUp) the crank pulled, as START and the crank (Space: CRANK
        // BACKWARD; CRANK FORWARD is its cabinet board's only, no developer key gives it); in the
        // service menu its navigation instead, pulled back down as VOLUME DOWN, pushed (GearDown) up
        // as VOLUME UP
        int menu = dd_in_service_menu(), leverBack = held(g_ddInputs, DD_GEARUP), leverForward = held(g_ddInputs, DD_GEARDOWN);
        g_ddKeyState = (held(g_ddInputs, DD_START) || held(g_ddInputs, DD_CRANK) || (!menu && leverBack) ? 1 : 0) | (held(g_ddInputs, DD_VIEW) ? 2 : 0);
        static const int latches[4] = {DD_TEST, DD_SERVICE, DD_VOLUP, DD_VOLDOWN};
        for (int i = 0; i < 4; i++)
            if (held(g_ddInputs, latches[i]) || (menu && i == 2 && leverForward) || (menu && i == 3 && leverBack))
                *(volatile unsigned *)at(DD_LATCHES + i * 4) = 1;
        *(volatile float *)at(DD_STEER) = wl_input_get(&g_ddInputs[DD_STEERING]) / 1000.0f; // -1 left
        // the game brakes only without gas: the brake is taken away from it, so the pedal pressed most wins
        int gas = wl_input_get(&g_ddInputs[DD_GAS]), brake = wl_input_get(&g_ddInputs[DD_BRAKE]);
        *(volatile float *)at(DD_THROTTLE) = gas > brake ? (gas - brake) / 1000.0f : 0.0f;
        g_ddBrake = brake / 1000.0f;
        if (g_ddLights)
            dd_lights();
        Sleep(4);
    }
}

// The game's screen (+0x4bf2b0 names it): 5 Track Select, 6 Truck Select, 7 Gearbox, 8 PIN Entry, 9 Name
// Entry (a new profile), 13 In Race. On the three choices a key of the keypad opens the PIN's entry,
// that key kept: the card's PIN typed there as in its entry (rtprofiles.cpp, 2)
static const unsigned DD_SCREEN = 0x970190;

static int dd_pin_mode(void)
{
    __try
    {
        int screen = *(volatile int *)at(DD_SCREEN);
        return screen >= 5 && screen <= 8 ? 2 : 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

static int dd_card_held(void)
{
    return held(g_ddInputs, DD_CARD);
}

static int install_dirtydrivin(void)
{
    if (!apply_fixes(DD_FIXES, (int)(sizeof DD_FIXES / sizeof DD_FIXES[0]), "fix"))
        return 0;
    // not among the fixes: the game plays without them
    static const Site *const brakeSites[] = {&DD_BRAKE_SLOT, &DD_AUTO_GAS};
    if (sites_ok(brakeSites, 2))
    {
        const unsigned brake = (unsigned)(size_t)(void *)dd_brake;
        put(DD_BRAKE_SLOT.va, &brake, 4, "developer keyboard's brake");
        wl_hook_code(at(DD_AUTO_GAS.va), (void *)dd_auto_gas, (void **)&oDdAutoGas, "Dirty Drivin's auto gas");
    }
    static const Site *const forceSites[] = {&DD_WHEEL_FORCE};
    if (sites_ok(forceSites, 1))
        wl_hook_code(at(DD_WHEEL_FORCE.va), (void *)dd_wheel_force, (void **)&oDdWheelForce, "Dirty Drivin's wheel force");
    static const Site *const lightSites[] = {&DD_LIGHTS};
    if (sites_ok(lightSites, 1))
    {
        lamps_declare(DD_LAMP_LIST, DD_LIGHT_COUNT, WL_N("les cartes de lumières de la borne"));
        g_ddLights = true;
    }
    // Its device's size comes from the screen's height (16:9 of it): on a low screen (1024x384: 680x384)
    // its loading stays on "Loading world". A 1360x768 screen told to it (VIRTUAL_DISPLAY), as
    // windowsarcadeloader's -r 1360x768
    wl_game_use_options("dirtydrivin");
    wl_game_option_hooks("AUTO_GAS", dd_auto_gas_option, NULL);
    wl_game_option_hooks("FFB_RUMBLE", dd_rumble_option, NULL);
    // its back buffer multisampled (2x): presented by the game, its picture never reaches the screen
    // (its loading text stays there); a plain one is placed as the others
    wl_display_no_multisample();
    wl_vscreen_minimum(1360, 768);
    if (!strstr(GetCommandLineA(), "-Windowed"))
        wl_log("rawthrills: Dirty Drivin' started without -WinPC -Windowed -r 1360x768 (its arguments in the game list)");
    void *gaks = (void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetAsyncKeyState");
    if (gaks)
        wl_hook_code(gaks, (void *)dd_get_async_key_state, (void **)&oGetAsyncKeyState, "GetAsyncKeyState (Dirty Drivin's START, VIEW)");
    CloseHandle(CreateThread(NULL, 0, dd_thread, NULL, 0, NULL));
    wl_inputs_set_table(g_ddInputs, DD_COUNT);
    wl_game_set_boards("Controls: the game's developer keyboard and coin board, from windowsloader's inputs",
                       "Motor board: the wheel's force and vibrations read from the game");
    return 1;
}

// ------------------------------------------------------------------------------
// The RIO board behind libusb0: Cars, Batman
// ------------------------------------------------------------------------------

enum
{
    RIO_STEERING,
    RIO_GAS,
    RIO_BRAKE,
    RIO_COIN,
    RIO_START,
    RIO_SERVICE,
    RIO_TEST,
    RIO_VOLUP,
    RIO_VOLDOWN,
    RIO_B1, // Batman FIRE (Cars: none, its switch 8 is the brake pedal)
    RIO_B2, // Cars JUMP, Batman VIEW
    RIO_B3, // Cars FLIP, Batman the brake button
    RIO_B4, // Cars CHATTER
    RIO_COUNT
};

static WlInput g_carsInputs[RIO_COUNT] = {
    {"Steering", "P1_Steer", WL_INPUT_AXIS, 0, 4095, 2048},
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 0, 4095, 0},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 0, 4095, 0},
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0},
    {"Start", "P1_Start", WL_INPUT_SWITCH, 0, 1, 0},
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeUp", "VolumeUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeDown", "VolumeDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"View", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"Jump", "Action", WL_INPUT_SWITCH, 0, 1, 0},
    {"Flip", "Nitro", WL_INPUT_SWITCH, 0, 1, 0},
    {"Chatter", "Overtake", WL_INPUT_SWITCH, 0, 1, 0},
};

static WlInput g_batmanInputs[RIO_COUNT] = {
    {"Steering", "P1_Steer", WL_INPUT_AXIS, 0, 4095, 2048},
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 0, 4095, 0},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 0, 4095, 0},
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0},
    {"Start", "P1_Start", WL_INPUT_SWITCH, 0, 1, 0},
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeUp", "VolumeUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"VolumeDown", "VolumeDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Fire", "Action", WL_INPUT_SWITCH, 0, 1, 0},
    {"View", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"Handbrake", "Handbrake", WL_INPUT_SWITCH, 0, 1, 0},
    {"Card", "P1_Card", WL_INPUT_SWITCH, 0, 1, 0}, // not on the board: the Aime card (rtprofiles.cpp)
};

static WlInput *g_rio;
static int g_rioBatman;
static int g_rioSwitch[RIO_COUNT]; // each input's switch number on the board, -1 none
static unsigned char g_rioCounters[0x13];
static int g_rioHeld[0x13];
static float (*g_rioForce)(void);

// (switch, byte of the packet after its 3-byte header, high nibble)
static const struct
{
    unsigned char id;
    unsigned char byte;
    unsigned char high;
} RIO_NIBBLES[19] = {{0x00, 0, 1}, {0x01, 0, 0}, {0x02, 1, 1}, {0x12, 1, 0}, {0x04, 2, 1}, {0x03, 2, 0}, {0x05, 3, 1},
                     {0x06, 3, 0}, {0x07, 5, 1}, {0x08, 5, 0}, {0x09, 6, 1}, {0x0a, 6, 0}, {0x0b, 7, 1}, {0x0c, 7, 0},
                     {0x11, 8, 1}, {0x0d, 9, 1}, {0x0e, 9, 0}, {0x0f, 10, 1}, {0x10, 10, 0}};

// libusb-win32's usb_bus and usb_device, the fields the game reads
struct UsbDevice;
struct UsbBus
{
    UsbBus *next, *prev;
    char dirname[512];
    UsbDevice *devices;
    unsigned location;
    UsbDevice *root_dev;
};
struct UsbDevice
{
    UsbDevice *next, *prev;
    char filename[512];
    UsbBus *bus;
    unsigned char descriptor[20]; // usb_device_descriptor (18 bytes, packed)
    void *config;
    void *dev;
    unsigned char devnum, num_children;
    void *children;
};

static UsbBus g_usbBus;
static UsbDevice g_usbDevice;

static int __cdecl husb_init(void)
{
    return 0;
}
static int __cdecl husb_find_busses(void)
{
    return 1;
}
static int __cdecl husb_find_devices(void)
{
    return 1;
}
static UsbBus *__cdecl husb_get_busses(void)
{
    return &g_usbBus;
}
static void *__cdecl husb_open(void *)
{
    wl_log("rawthrills: %s: RIO board opened", g_title);
    return &g_usbBus;
}
static int __cdecl husb_close(void *)
{
    return 0;
}
static int __cdecl husb_set_configuration(void *, int)
{
    return 0;
}
static int __cdecl husb_claim_interface(void *, int)
{
    return 0;
}
static int __cdecl husb_release_interface(void *, int)
{
    return 0;
}
static int __cdecl husb_control_msg(void *, int, int, int, int, char *, int size, int)
{
    return size;
}

// The game's commands (its lamps, its handshake): taken
static int __cdecl husb_write(void *, int, char *, int size, int)
{
    return size;
}

// A type 2 packet: the switches' change counters, the analog values
static int __cdecl husb_read(void *, int, char *bytes, int size, int)
{
    Sleep(4); // the board reports continuously
    int down[0x13] = {0};
    for (int i = 0; i < RIO_COUNT; i++)
        if (g_rioSwitch[i] >= 0 && wl_input_get(&g_rio[i]))
            down[g_rioSwitch[i]] = 1;
    if (wl_input_get(&g_rio[RIO_BRAKE]) > 4095 / 3)
        down[0x08] = 1; // switch 8: Batman's brake button, Cars' brake pedal (its test menu's Brake Pedal, 4000)
    for (int i = 0; i < 0x13; i++)
        if (down[i] != g_rioHeld[i])
        {
            g_rioCounters[i]++;
            g_rioHeld[i] = down[i];
        }
    force(g_rioForce());
    unsigned char packet[64] = {2};
    unsigned char *p = packet + 3;
    for (int i = 0; i < 19; i++)
    {
        unsigned char c = g_rioCounters[RIO_NIBBLES[i].id] & 0x0f;
        p[RIO_NIBBLES[i].byte] |= RIO_NIBBLES[i].high ? (unsigned char)(c << 4) : c;
    }
    unsigned short analogs[4] = {(unsigned short)wl_input_get(&g_rio[RIO_STEERING]), (unsigned short)wl_input_get(&g_rio[RIO_GAS]),
                                 (unsigned short)wl_input_get(&g_rio[RIO_BRAKE]), 0};
    for (int i = 0; i < 4; i++)
    {
        p[11 + i / 2] |= (unsigned char)(((analogs[i] >> 8) & 0x0f) << (i % 2 == 0 ? 4 : 0));
        p[13 + i] = (unsigned char)analogs[i];
    }
    if (g_rioBatman)
    {
        // Batman reads two keypad nibbles after them (0xF released): its key's own digit 0-9, 10 *,
        // 11 # (as its switch test shows them), not keypad_key()'s order (1-9, *, 0, #)
        static const unsigned char digit[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0, 11};
        unsigned char k = keypad_key(), d = k == KEYPAD_NONE ? 0x0f : digit[k];
        // the PIN an Aime card types for the player
        char typed = wl_rtprofiles_key();
        if (typed)
            d = typed == '*' ? 10 : typed == '#' ? 11 : (unsigned char)(typed - '0');
        p[17] = (unsigned char)((d << 4) | 0x0f);
    }
    int n = size < 0 ? 0 : size > 64 ? 64 : size;
    memcpy(bytes, packet, n);
    return n;
}

static void *ousb_init, *ousb_find_busses, *ousb_find_devices, *ousb_get_busses, *ousb_open, *ousb_close, *ousb_set_configuration,
    *ousb_claim_interface, *ousb_release_interface, *ousb_control_msg, *ousb_interrupt_write, *ousb_interrupt_read, *ousb_bulk_write,
    *ousb_bulk_read;

#define RIO_HOOK(name, detour) {L"libusb0.dll", #name, (void *)detour, &o##name, 0}
static WlHook g_carsUsb[] = {
    RIO_HOOK(usb_init, husb_init), RIO_HOOK(usb_find_busses, husb_find_busses), RIO_HOOK(usb_find_devices, husb_find_devices),
    RIO_HOOK(usb_get_busses, husb_get_busses), RIO_HOOK(usb_open, husb_open), RIO_HOOK(usb_close, husb_close),
    RIO_HOOK(usb_set_configuration, husb_set_configuration), RIO_HOOK(usb_claim_interface, husb_claim_interface),
    RIO_HOOK(usb_release_interface, husb_release_interface), RIO_HOOK(usb_control_msg, husb_control_msg),
    RIO_HOOK(usb_interrupt_write, husb_write), RIO_HOOK(usb_interrupt_read, husb_read)};
static WlHook g_batmanUsb[] = {
    RIO_HOOK(usb_init, husb_init), RIO_HOOK(usb_find_busses, husb_find_busses), RIO_HOOK(usb_find_devices, husb_find_devices),
    RIO_HOOK(usb_get_busses, husb_get_busses), RIO_HOOK(usb_open, husb_open), RIO_HOOK(usb_close, husb_close),
    RIO_HOOK(usb_set_configuration, husb_set_configuration), RIO_HOOK(usb_claim_interface, husb_claim_interface),
    RIO_HOOK(usb_release_interface, husb_release_interface), RIO_HOOK(usb_bulk_write, husb_write), RIO_HOOK(usb_bulk_read, husb_read)};

static void rio_install(WlInput *inputs, int count, int batman, float (*forceFn)(void))
{
    strcpy_s(g_usbBus.dirname, sizeof g_usbBus.dirname, "bus");
    g_usbBus.devices = &g_usbDevice;
    strcpy_s(g_usbDevice.filename, sizeof g_usbDevice.filename, "\\\\.\\rio");
    g_usbDevice.bus = &g_usbBus;
    g_usbDevice.descriptor[0] = 18;
    g_usbDevice.descriptor[1] = 1;
    g_usbDevice.descriptor[8] = 0x70, g_usbDevice.descriptor[9] = 0x0c;  // VID 0C70
    g_usbDevice.descriptor[10] = 0x80, g_usbDevice.descriptor[11] = 0x07; // PID 0780
    g_usbDevice.descriptor[17] = 1;
    g_usbDevice.devnum = 1;
    g_rio = inputs;
    g_rioBatman = batman;
    g_rioForce = forceFn;
    // the switches: 0 coin 1, 1 coin 2, 2 bill, 3 service, 4 test, 5 / 6 volume up / down; Cars 7
    // START, 8 the brake pedal (no VIEW in its switch test), 9 flip, 0xA jump, 0xB chatter; Batman 7 fire,
    // 8 the brake button, 9 START, 0xA VIEW. Switch 8 also from the brake pedal past a third (husb_read)
    for (int i = 0; i < RIO_COUNT; i++)
        g_rioSwitch[i] = -1;
    g_rioSwitch[RIO_COIN] = 0, g_rioSwitch[RIO_SERVICE] = 3, g_rioSwitch[RIO_TEST] = 4;
    g_rioSwitch[RIO_VOLUP] = 5, g_rioSwitch[RIO_VOLDOWN] = 6;
    if (batman)
        g_rioSwitch[RIO_B1] = 7, g_rioSwitch[RIO_B3] = 8, g_rioSwitch[RIO_START] = 9, g_rioSwitch[RIO_B2] = 10;
    else
        g_rioSwitch[RIO_START] = 7, g_rioSwitch[RIO_B3] = 9, g_rioSwitch[RIO_B2] = 10, g_rioSwitch[RIO_B4] = 11;
    if (batman)
        wl_hooks_add(g_batmanUsb, (int)(sizeof g_batmanUsb / sizeof g_batmanUsb[0]));
    else
        wl_hooks_add(g_carsUsb, (int)(sizeof g_carsUsb / sizeof g_carsUsb[0]));
    wl_inputs_set_table(inputs, count);
    wl_game_set_boards("Controls on Raw Thrills RIO board (USB, behind libusb0)", "Motor board: the wheel's force read from the game");
}

// ------------------------------------------------------------------------------
// Cars: its HASP key (the API linked in the program) answered; the calibration's clamps made
// unsigned (an infinite scale while calibrating gives a negative index: a crash)
// ------------------------------------------------------------------------------

static const Fix CARS_FIXES[] = {
    {{0x81ef22, {0x7e, 0x07, 0xc7, 0x45, 0xf0, 0xff, 0x0f}, 7}, {0x76}, 1},
    {{0x81f2ee, {0x7e, 0x07, 0xc7, 0x45, 0xf0, 0xff, 0x0f}, 7}, {0x76}, 1},
};

// login, logout, read, write, decrypt, encrypt (stdcall)
static const Site CARS_HASP[6] = {
    {0x147f67d, {0x56, 0x8b, 0x74, 0x24, 0x0c, 0x85, 0xf6}, 7}, {0x14959f0, {0x56, 0x8b, 0x74, 0x24, 0x08, 0x6a, 0x00}, 7},
    {0x1494504, {0x57, 0x8b, 0x7c, 0x24, 0x18, 0x85, 0xff}, 7}, {0x14c049f, {0x57, 0x8b, 0x7c, 0x24, 0x18, 0x85, 0xff}, 7},
    {0x148fd65, {0x53, 0x8b, 0x5c, 0x24, 0x0c, 0x85, 0xdb}, 7}, {0x14c8ab7, {0x53, 0x8b, 0x5c, 0x24, 0x0c, 0x85, 0xdb}, 7},
};

static unsigned char g_dongle[256]; // its memory: the serial number at 0x28, a counter at 0x2C
static CRITICAL_SECTION g_dongleLock;

static unsigned __stdcall hasp_login(unsigned, void *, unsigned *handle)
{
    if (handle)
        *handle = 1;
    return 0;
}
static unsigned __stdcall hasp_logout(unsigned)
{
    return 0;
}
static unsigned __stdcall hasp_read(unsigned, unsigned, unsigned offset, unsigned length, unsigned char *buffer)
{
    EnterCriticalSection(&g_dongleLock);
    for (unsigned i = 0; i < length; i++)
        buffer[i] = offset + i < sizeof g_dongle ? g_dongle[offset + i] : 0;
    LeaveCriticalSection(&g_dongleLock);
    return 0;
}
static unsigned __stdcall hasp_write(unsigned, unsigned, unsigned offset, unsigned length, const unsigned char *buffer)
{
    EnterCriticalSection(&g_dongleLock);
    for (unsigned i = 0; i < length; i++)
        if (offset + i < sizeof g_dongle)
            g_dongle[offset + i] = buffer[i];
    LeaveCriticalSection(&g_dongleLock);
    return 0;
}
// The game encrypts "Flynn Lives" at its start, and checks every few seconds that it decrypts back:
// the data left as it is
static unsigned __stdcall hasp_crypt(unsigned, void *, unsigned)
{
    return 0;
}

// The wheel's force the race (or the test menu) sets: [[0x18AE0D8] + 0x1B4] + 0x258, > 0 pushing left,
// written by the wheel's thread (+0x8217e0), which runs once its motor's PortTalk is open
static float cars_force(void)
{
    unsigned s = read_u32(0x18ae0d8), t = s ? read_u32(s + 0x1b4) : 0;
    return t ? read_float(t + 0x258) : 0.0f;
}

static int install_cars(void)
{
    const Site *sites[] = {&CARS_HASP[0], &CARS_HASP[1], &CARS_HASP[2], &CARS_HASP[3], &CARS_HASP[4], &CARS_HASP[5]};
    if (!sites_ok(sites, 6) || !apply_fixes(CARS_FIXES, 2, "calibration clamp (unsigned)"))
        return 0;
    InitializeCriticalSection(&g_dongleLock);
    unsigned serial = 1;
    memcpy(g_dongle + 0x28, &serial, 4);
    const void *fakes[6] = {(void *)hasp_login, (void *)hasp_logout, (void *)hasp_read, (void *)hasp_write, (void *)hasp_crypt, (void *)hasp_crypt};
    for (int i = 0; i < 6; i++)
        redirect(CARS_HASP[i].va, fakes[i], "HASP key (answered)");
    rio_install(g_carsInputs, RIO_COUNT, 0, cars_force);
    // its wheel's motor (+0x8222e0) on the parallel port through the PortTalk driver: without it
    // open, the wheel's object is dropped, its thread never runs and the force stays 0
    wl_vdev_register(&g_portTalk);
    // its Bink videos decoded into its own L8 textures, read back each frame (green blocks otherwise)
    wl_d3d9_video_textures_managed();
    return 1;
}

// ------------------------------------------------------------------------------
// Batman: its cabinet's HASP check (without it the level's loading spins), the cabinet mode 3 (the
// key of a cabinet; 2 a service key, drawing a green overlay)
// ------------------------------------------------------------------------------

static const Site BATMAN_CHECK = {0x1384dc0, {0x55, 0x8b, 0xec, 0x51, 0xa1, 0x44, 0x0c, 0xa7, 0x01}, 9};
static const Site BATMAN_CHECK_CALL = {0x12fb700, {0xe8, 0xbb, 0x96, 0x08, 0x00, 0x85, 0xc0, 0x75, 0x09}, 9};
static const unsigned BATMAN_MODE = 0x1a70c44;
static const Site BATMAN_FORCE_READ = {0x146b422, {0xf3, 0x0f, 0x10, 0x05, 0x24, 0xf5, 0xab, 0x01}, 8}; // its own debug display reads the force
static const unsigned BATMAN_FORCE = 0x1abf524;

static float batman_force(void)
{
    float f = read_float((unsigned)(size_t)at(BATMAN_FORCE)) / 1.2f;
    return f < -1 ? -1.0f : f > 1 ? 1.0f : f;
}

static float no_force(void)
{
    return 0.0f;
}

// Where a PIN can be typed: its wrapper's state 1 (+0x1c9c180) with its mode (+0x1c9c4e4) "Stage"
// (the mission's choice: "use keypad to sign in", a key opens the PIN) or "Pin" (its entry; "Name"
// follows for a new profile), as the wrapper's own drawing of the PIN tells it (+0x13f0da0)
static const unsigned BATMAN_UI_STATE = 0x1c9c180, BATMAN_UI_MODE = 0x1c9c4e4;

static int batman_pin_mode(void)
{
    __try
    {
        const char *mode = (const char *)at(BATMAN_UI_MODE);
        if (*(volatile int *)at(BATMAN_UI_STATE) != 1)
            return 0;
        return !strcmp(mode, "Pin") ? 2 : !strcmp(mode, "Stage") ? 1 : 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

static int batman_card_held(void)
{
    return held(g_batmanInputs, RIO_B4);
}

static int install_batman(void)
{
    const Site *sites[] = {&BATMAN_CHECK, &BATMAN_CHECK_CALL};
    if (!sites_ok(sites, 2))
        return 0;
    unsigned mode = 3;
    put(BATMAN_MODE, &mode, 4, "cabinet mode (a cabinet's key)");
    put(BATMAN_CHECK.va, RET1, 6, "cabinet's HASP check (passed)");
    int ffb = site_ok(&BATMAN_FORCE_READ);
    if (!ffb)
        wl_log("rawthrills: %s: unexpected code reading its wheel force: no force", g_title);
    rio_install(g_batmanInputs, RIO_COUNT, 1, ffb ? batman_force : no_force);
    wl_vscreen_picture(1360, 768);
    return 1;
}

// ------------------------------------------------------------------------------
// The games
// ------------------------------------------------------------------------------

enum
{
    FAM_JAMMA,
    FAM_NICKTOONS,
    FAM_H2O,
    FAM_SUPERCARS,
    FAM_SUPERBIKES2,
    FAM_DIRTYDRIVIN,
    FAM_CARS,
    FAM_BATMAN,
    FAM_SNOCROSS
};

struct RtKnown
{
    const char *name, *title;
    DWORD crc32; // its sdaemon.exe's (zlib's)
    unsigned base;
    int family;
    const RtGame *jamma;
};

static const RtKnown g_known[] = {
    {"fnfsb", "The Fast and the Furious Super Bikes", 0x25ED956B, 0x400000, FAM_JAMMA, &g_superbikes},
    {"fnf", "The Fast and the Furious", 0x9AEBF60F, 0x400000, FAM_JAMMA, &g_fnf},
    {"fnfdrift", "The Fast and the Furious Drift", 0x8467C744, 0x400000, FAM_JAMMA, &g_drift},
    // the TeknoParrot collection's copy (Drift 3.03): the same program (2010), every fix's bytes and
    // fixed reads (the menus' state 0x59a3d4, the records, the wheel's force) where this one has them; the rest of
    // the two copies is not compared (scripts/pe_pages.py lists a copy's pages to diff)
    {"fnfdrift", "The Fast and the Furious Drift", 0x8DB683D1, 0x400000, FAM_JAMMA, &g_drift},
    {"nicktoons", "Nicktoons Nitro Racing", 0xEC2F7B39, 0x400000, FAM_NICKTOONS, &g_nicktoons},
    {"h2overdrive", "H2Overdrive", 0x30E58AB0, 0x400000, FAM_H2O, NULL},
    {"fnfsc", "The Fast and the Furious SuperCars", 0xB01B9D7D, 0x400000, FAM_SUPERCARS, NULL},
    {"fnfsb2", "The Fast and the Furious Super Bikes 2", 0x66E8AD40, 0x400000, FAM_SUPERBIKES2, NULL},
    {"dirtydrivin", "Dirty Drivin'", 0xA933D4E5, 0x400000, FAM_DIRTYDRIVIN, NULL},
    // the TeknoParrot collection's copy (2025): the same program, every fix's bytes where this one has them
    {"dirtydrivin", "Dirty Drivin'", 0x2163043D, 0x400000, FAM_DIRTYDRIVIN, NULL},
    {"cars", "Cars", 0xE0444E25, 0x400000, FAM_CARS, NULL},
    {"batman", "Batman", 0x0F66E24E, 0x12d0000, FAM_BATMAN, NULL},
    {"snocross", "Winter X Games SnoCross", 0x873E033B, 0x400000, FAM_SNOCROSS, NULL},
};

// Drift linked: its networking's start writes on its boot text (+0x44d290, the object at
// +0x5998d8), which its start has already destroyed in this copy: nothing written without it
typedef void(__cdecl *DriftTextFn)(int);
static DriftTextFn oDriftText;

static void __cdecl drift_text(int arg)
{
    if (*(void *volatile *)at(0x5998d8))
        oDriftText(arg);
}

// Drift's wheel calibration (asked at the first start, its write folder empty): +0x457240 widens a
// channel's range by each sample (value, its min and max slots, min / max bytes, ...). Its steering
// (+0x45742c, the board's byte at 0x45b5690) gives no min byte (NULL), which its first sample after
// the reset (+0x4562c2, the min slot 0) writes all the same: a write to address 0 at +0x57292 once the
// wheel reads more than 1, so at once. A byte of its own given instead
typedef int(__cdecl *DriftCalibrateFn)(int, int, int, unsigned char *, unsigned char *, unsigned char *, unsigned char *, int);
static DriftCalibrateFn oDriftCalibrate;

static int __cdecl drift_calibrate(int value, int minSlot, int maxSlot, unsigned char *minByte, unsigned char *maxByte,
                                   unsigned char *a6, unsigned char *a7, int first)
{
    static unsigned char spare;
    return oDriftCalibrate(value, minSlot, maxSlot, minByte ? minByte : &spare, maxByte, a6, a7, first);
}

// The link (link.h): [Game.<name>] LINK and CABINET, the game's own sockets made the link's
static int g_family;

// Cars' settings (ArcadeFiles\save_settings.txt): a line "<check>:KEY=VALUE" each, the check Bob
// Jenkins' lookup2 hash (1996, public domain) of "KEY=VALUE" from 0 (+0x76ce70), in decimal.
// Its wheel's force always on (STG_ALLOW_WHEEL_EFFECTS: off in the known copies, no force at
// all); linked, its networking on and its network ID CABINET - 1 as it reads them, each line's
// check made again in as many digits (zeros first); the file left as it is
static unsigned lookup2(const unsigned char *k, unsigned length)
{
    unsigned a = 0x9e3779b9, b = 0x9e3779b9, c = 0, len = length;
#define MIX(a, b, c)                                                                                                                  \
    {                                                                                                                                 \
        a -= b, a -= c, a ^= c >> 13;                                                                                                 \
        b -= c, b -= a, b ^= a << 8;                                                                                                  \
        c -= a, c -= b, c ^= b >> 13;                                                                                                 \
        a -= b, a -= c, a ^= c >> 12;                                                                                                 \
        b -= c, b -= a, b ^= a << 16;                                                                                                 \
        c -= a, c -= b, c ^= b >> 5;                                                                                                  \
        a -= b, a -= c, a ^= c >> 3;                                                                                                  \
        b -= c, b -= a, b ^= a << 10;                                                                                                 \
        c -= a, c -= b, c ^= b >> 15;                                                                                                 \
    }
    for (; len >= 12; k += 12, len -= 12)
    {
        a += k[0] + ((unsigned)k[1] << 8) + ((unsigned)k[2] << 16) + ((unsigned)k[3] << 24);
        b += k[4] + ((unsigned)k[5] << 8) + ((unsigned)k[6] << 16) + ((unsigned)k[7] << 24);
        c += k[8] + ((unsigned)k[9] << 8) + ((unsigned)k[10] << 16) + ((unsigned)k[11] << 24);
        MIX(a, b, c);
    }
    c += length;
    switch (len)
    {
    case 11: c += (unsigned)k[10] << 24; // fall through
    case 10: c += (unsigned)k[9] << 16;  // fall through
    case 9: c += (unsigned)k[8] << 8;    // fall through
    case 8: b += (unsigned)k[7] << 24;   // fall through
    case 7: b += (unsigned)k[6] << 16;   // fall through
    case 6: b += (unsigned)k[5] << 8;    // fall through
    case 5: b += k[4];                   // fall through
    case 4: a += (unsigned)k[3] << 24;   // fall through
    case 3: a += (unsigned)k[2] << 16;   // fall through
    case 2: a += (unsigned)k[1] << 8;    // fall through
    case 1: a += k[0];
    }
    MIX(a, b, c);
#undef MIX
    return c;
}

static void cars_settings_read(unsigned char *data, DWORD size, unsigned long long)
{
    static const struct
    {
        const char *key;
        int cabinet; // the value: CABINET - 1, or 1
        int linked;  // only when linked
    } keys[] = {{":STG_NETWORK_ENABLED=", 0, 1}, {":STG_NETWORK_ID=", 1, 1}, {":STG_ALLOW_WHEEL_EFFECTS=", 0, 0}};
    for (int k = 0; k < 3; k++)
    {
        if (keys[k].linked && !wl_link_count())
            continue;
        size_t n = strlen(keys[k].key);
        for (DWORD i = 1; i + n + 1 < size; i++)
        {
            if (memcmp(data + i, keys[k].key, n) || data[i + n] < '0' || data[i + n] > '9' || (data[i + n + 1] != '\r' && data[i + n + 1] != '\n'))
                continue;
            unsigned char want = (unsigned char)(keys[k].cabinet ? '0' + (wl_link_cabinet() - 1) : '1');
            if (data[i + n] == want)
                continue;
            DWORD start = i; // the check's first digit
            while (start > 0 && data[start - 1] >= '0' && data[start - 1] <= '9')
                start--;
            unsigned char line[64];
            unsigned len = (unsigned)n; // "KEY=VALUE" without the colon
            memcpy(line, data + i + 1, n - 1);
            line[n - 1] = want;
            char check[16];
            int digits = (int)(i - start);
            int made = snprintf(check, sizeof check, "%0*u", digits, lookup2(line, len));
            if (made != digits)
            {
                wl_log("rawthrills: %s: its %.*s not changed (its check would not fit)", g_title, (int)n - 2, keys[k].key + 1);
                continue;
            }
            wl_log("rawthrills: %s: its %.*s read %c, not %c (%s)", g_title, (int)n - 2, keys[k].key + 1, want, data[i + n],
                   keys[k].linked ? "the link" : "the wheel's force on");
            memcpy(data + start, check, (size_t)digits);
            data[i + n] = want;
        }
    }
}

// The machine ID in the game's preferences (its folder's prefs: a 4-byte header, then its entries,
// each one's value at +0x28), the file left as it is. Linked, read as CABINET - 1, its networking
// on: otherwise two cabinets call themselves machine 0 in their announcements (byte 7) and each races
// alone (SuperCars, its "JOIN IN NOW!" shown) or never starts a game (SnoCross).
// SnoCross: 59 entries of 0x84 bytes named STR_PR<n>, its machine ID entry 43. SuperCars and Super
// Bikes 2: entries of 0x80 bytes, their name at +8: "Current Machine ID", "Network enabled"
static void prefs_set(unsigned char *data, DWORD size, unsigned long long offset, unsigned long long at, int want, const char *what)
{
    if (at < offset || at + 4 > offset + size)
        return;
    int *value = (int *)(data + (at - offset));
    if (*value != want)
    {
        wl_log("rawthrills: %s: its %s (prefs) read %d, not %d (the link)", g_title, what, want, *value);
        *value = want;
    }
}

static void rt_prefs_read(unsigned char *data, DWORD size, unsigned long long offset)
{
    int machine = wl_link_cabinet() - 1;
    if (g_family == FAM_SNOCROSS)
    {
        prefs_set(data, size, offset, 4 + 0x84ull * 43 + 0x28, machine, "machine ID (entry 43)");
        return;
    }
    static const struct
    {
        const char *name;
        int machine; // the value: CABINET - 1, or 1
    } keys[] = {{"Current Machine ID", 1}, {"Network enabled", 0}};
    for (int k = 0; k < 2; k++)
    {
        size_t n = strlen(keys[k].name) + 1; // with its 0
        for (DWORD i = 8; i + n <= size; i++)
            if ((offset + i - 4) % 0x80 == 8 && !memcmp(data + i, keys[k].name, n))
                prefs_set(data, size, offset, offset + i + 0x20, keys[k].machine ? machine : 1, keys[k].name);
    }
}

// Dirty Drivin's machine ID (LocalSettings.txt's Network.MachineId: 0 its network off, 1..8 the
// player, two cabinets with the same one "ID conflict"): its settings' table (CLocalSettingsNetwork,
// m_nMachineId's entry at +0x7bddd0: type 1, its name, its default) gives the default the file's
// commented line leaves; a line of the file that sets it is read with this number, the file left as it is.
// Linked (LINK = AUTO: the number found on the network), CABINET; alone, 0
static const unsigned DD_MACHINE_ENTRY = 0x7bddd0, DD_MACHINE_NAME = 0x7395b4;
static int g_ddMachine;

static void dd_local_settings_read(unsigned char *data, DWORD size, unsigned long long)
{
    static const char key[] = "Network.MachineId=";
    const DWORD n = (DWORD)sizeof key - 1;
    for (DWORD i = 0; i + n < size; i++)
    {
        if ((i && data[i - 1] != '\n') || memcmp(data + i, key, n))
            continue;
        DWORD d = i + n, e = d;
        while (e < size && data[e] >= '0' && data[e] <= '9')
            e++;
        if (e == d)
            continue;
        int was = atoi((const char *)data + d);
        // the same width: leading zeros
        int v = g_ddMachine;
        for (DWORD k = e; k > d; k--, v /= 10)
            data[k - 1] = (unsigned char)('0' + v % 10);
        if (was != g_ddMachine)
            wl_log("rawthrills: %s: LocalSettings.txt's Network.MachineId read %d, not %d", g_title, g_ddMachine, was);
    }
}

static void dd_machine_id(int linked)
{
    g_ddMachine = linked ? wl_link_cabinet() : 0;
    unsigned *entry = (unsigned *)at(DD_MACHINE_ENTRY);
    if (entry[0] == 1 && entry[1] == DD_MACHINE_NAME)
    {
        unsigned v = (unsigned)g_ddMachine;
        put(DD_MACHINE_ENTRY + 8, &v, 4, "Network.MachineId's default");
    }
    else
        wl_log("rawthrills: %s: its settings' table not where it was expected: Network.MachineId left as the file gives it", g_title);
    wl_files_read_filter("LocalSettings.txt", dd_local_settings_read);
    wl_log("rawthrills: %s: Network.MachineId %d (%s)", g_title, g_ddMachine,
           linked ? "the link: its network on, this cabinet's number" : "alone: its network off");
}

// The games keeping every player in one file (+0x484d90 Drift's write_info: the PIN's record, else a
// free one, else the oldest; read again at each look up): <magic> <records used>, then the records,
// the PIN's text at their start (up to 10 digits), the name at +11, the age at +0x13
typedef struct
{
    const char *game;     // ArcServer's name
    const wchar_t *file;  // in the game's folder
    unsigned size, count; // the records
    // The game's screen (its setter: mov eax, [esp+4]; mov [screen], eax; ret): the choices (stage,
    // transmission, car, upgrade; "use keypad to enter PIN", a key opening the PIN's entry) first..last,
    // the PIN's entry pin; 0 the attract, 0xB 0xC a race
    unsigned screen, first, last, pin;
} RtRecords;

static const RtRecords *rt_records(void)
{
    static const RtRecords fnf = {"fnf", L"money_players.pdt", 240, 3000, 0x5ab0ac, 3, 7, 8},
                           drift = {"fnfdrift", L"mp.pdt", 295, 3000, 0x59a3d0, 3, 6, 7},
                           supercars = {"fnfsc", L"mp.pdt", 269, 1024, 0x76f1b4, 3, 6, 7};
    if (g_jamma == &g_fnf)
        return &fnf;
    if (g_jamma == &g_drift)
        return &drift;
    if (g_family == FAM_SUPERCARS)
        return &supercars;
    return NULL;
}

// Whether the game takes the PIN now (rtprofiles.cpp): on the choices (stage, car; "use keypad to enter
// PIN") a key opens the PIN's entry (+0x4272d0 Drift's: the digits emptied, 2 s before it reads the
// keypad), at most once in 4 s; the PIN typed in the entry; elsewhere (the attract, the name's entry, a
// race) the card waits on the reader
static int rt_pin_mode(void)
{
    const RtRecords *records = rt_records();
    unsigned screen = *(volatile unsigned *)at(records->screen);
    if (screen == records->pin)
        return 2;
    static DWORD opened;
    DWORD now = GetTickCount();
    if (screen >= records->first && screen <= records->last && (!opened || now - opened > 4000))
    {
        opened = now;
        return 1;
    }
    return 0;
}

// The game's screen (rt_records'), 0 when not known
static unsigned rt_screen(void)
{
    const RtRecords *records = rt_records();
    return records ? *(volatile unsigned *)at(records->screen) : 0;
}

static void rt_first_gear(const char *value)
{
    g_firstGear = wl_parse_bool(value, 0);
}

static int rt_card_held(void)
{
    WlInput *in = wl_input_find("Card");
    return in && wl_input_get(in) != 0;
}

static void rt_settings(void)
{
    wl_rtffb_settings();
    if (g_family == FAM_SUPERCARS)
        sc_resolution_settings();
    // The Fast and the Furious and Drift: their 640x480 drawn at [Display] WIDTH x HEIGHT
    if (g_family == FAM_JAMMA && (g_jamma == &g_fnf || g_jamma == &g_drift))
    {
        int w = wl_settings_get_int("Display", "WIDTH", 0), h = wl_settings_get_int("Display", "HEIGHT", 0);
        const int wide = rt_wide_size(&w, &h);
        if (w >= 320 && h >= 240)
            wl_d3d8_render_scale(640, 480, w, h, !wide ? NULL : g_jamma == &g_fnf ? fnf_race : drift_race);
    }
    int linked = wl_link_settings(GetModuleHandleW(NULL));
    if (g_family == FAM_DIRTYDRIVIN)
        dd_machine_id(linked);
    if (g_family == FAM_BATMAN)
        wl_rtprofiles_start("batman", batman_pin_mode, batman_card_held);
    if (g_family == FAM_DIRTYDRIVIN)
    {
        g_ddAutoGas = wl_game_option_bool("AUTO_GAS");
        char rumble[16];
        wl_game_option("FFB_RUMBLE", rumble, sizeof rumble);
        dd_rumble_option(rumble);
        wl_log("rawthrills: %s: vibrations at %ld%% (FFB_RUMBLE)", g_title, g_ddRumble);
        // RuntimeData\Profiles\<PIN>.txt and its .bak (+0x406780)
        wl_rtprofiles_files(L".txt", L".bak", NULL);
        wl_rtprofiles_start("dirtydrivin", dd_pin_mode, dd_card_held);
    }
    const RtRecords *records = rt_records();
    if (records)
        g_leverStart = g_firstGear = wl_game_option_bool("FIRST_GEAR");
    if (records)
    {
        wl_rtprofiles_records(records->file, 8, records->size, records->count, 0x13);
        wl_rtprofiles_start(records->game, rt_pin_mode, rt_card_held);
    }
    if (g_family == FAM_CARS)
        wl_files_read_filter("save_settings.txt", cars_settings_read);
    if (!linked)
        return;
    if (g_family == FAM_SNOCROSS || g_family == FAM_SUPERCARS || g_family == FAM_SUPERBIKES2)
        wl_files_read_filter("prefs", rt_prefs_read);
    // Super Bikes' copy writes its switches' byte itself at its start (+0x44aae6, mov byte ss:[+0x5544b1],
    // 0: the link off, machine 1), which its reading of them (+0x44e130) then takes: linked, the
    // byte written is CABINET's (0x80 the link, machine ID - 1), as the board's report gives it
    static const Site SB_DIPS = {0x44aae6, {0x36, 0xc6, 0x05, 0xb1, 0x44, 0x55, 0x00, 0x00}, 8};
    if (g_jamma == &g_superbikes && site_ok(&SB_DIPS))
    {
        unsigned char dips = (unsigned char)(0x80 | ((wl_link_cabinet() - 1) & 7));
        put(SB_DIPS.va + 7, &dips, 1, "switches' byte written at its start (CABINET's)");
    }
    if (g_family == FAM_H2O && site_ok(&H2_POSITION))
    {
        wl_link_virtual_net_from("192.168.1", 11);
        wl_link_virtual_name();
        unsigned char code[5] = {0xB8}; // mov eax, CABINET
        *(unsigned *)(code + 1) = (unsigned)wl_link_cabinet();
        put(H2_POSITION.va, code, 5, "network position (CABINET)");
        wl_log("rawthrills: %s: linked as player %d, 192.168.1.%d", g_title, wl_link_cabinet(), 10 + wl_link_cabinet());
    }
}

// The cabinet's reboot after a change of the game's settings (the link's DIP switches, its machine
// ID): ExitWindowsEx ends the game, the launcher starts it again (wl_system_reboot_restarts). The
// Fast and the Furious's copy has its ExitWindowsEx removed, Super Bikes' and SuperCars' their reboot
// function made a ret (the function returns, the game then stands still in an endless loop), Super
// Bikes 2's its ExitWindowsEx jumped over: that function (its endless wait) ends the game the same way
static const Site FNF_REBOOT = {0x477b90, {0x83, 0xec, 0x14, 0x8d, 0x44, 0x24, 0x00, 0x56}, 8};
static const Site SB_REBOOT = {0x450b10, {0xc3, 0x90, 0x90, 0x56, 0xc7, 0x44, 0x24, 0x04}, 8};
static const Site SC_REBOOT = {0x460b30, {0xc3, 0x90, 0x90, 0x68, 0xb4, 0xa0, 0x62, 0x00}, 8};
// Super Bikes 2's: its ExitWindowsEx jumped over (+0x69874), then an endless Sleep (+0x6989a, the
// screen "Rebooting!!!" left): the game ends there
static const Site SB2_REBOOT = {0x46989a, {0x8b, 0x35, 0x7c, 0x71, 0x71, 0x00, 0x6a, 0x64}, 8};

static void __cdecl rt_reboot(void)
{
    wl_log("rawthrills: %s: the game reboots its cabinet (its reboot removed in this copy); it ends here, the launcher starts it again",
           g_title);
    wl_system_reboot();
}

// The games look for a window of theirs already open (EnumWindows, The Fast and the Furious's
// "RawApp" before it makes its own) and leave if they find one: only this process's windows are
// shown to them, so two cabinets of a link run on one PC
struct RtEnum
{
    WNDENUMPROC fn;
    LPARAM param;
};

static BOOL CALLBACK rt_enum_own(HWND w, LPARAM p)
{
    const RtEnum *e = (const RtEnum *)p;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    return pid != GetCurrentProcessId() || e->fn(w, e->param);
}

static BOOL(WINAPI *oEnumWindows)(WNDENUMPROC, LPARAM);
static BOOL WINAPI rt_enum_windows(WNDENUMPROC fn, LPARAM param)
{
    RtEnum e = {fn, param};
    return fn ? oEnumWindows(rt_enum_own, (LPARAM)&e) : oEnumWindows(fn, param);
}

int wl_game_rawthrills(const wchar_t *exePath, const char **name, const char **title)
{
    const wchar_t *base = wcsrchr(exePath, L'\\');
    base = base ? base + 1 : exePath;
    if (_wcsicmp(base, L"sdaemon.exe"))
        return 0;
    g_exe = (unsigned char *)GetModuleHandleW(NULL);
    DWORD crc = wl_game_exe_crc32();
    const RtKnown *k = NULL;
    for (int i = 0; i < (int)(sizeof g_known / sizeof g_known[0]); i++)
        if (g_known[i].crc32 == crc)
            k = &g_known[i];
    if (!k)
    {
        wl_log("game: a Raw Thrills sdaemon.exe (CRC32 %08lX) windowsloader does not know yet: observing only", crc);
        return 0;
    }
    *name = k->name;
    *title = g_title = k->title;
    g_base = k->base;
    wl_log("game: %s (Raw Thrills PC, sdaemon.exe CRC32 %08lX)", *title, crc);
    g_family = k->family;
    int ok = 0;
    switch (k->family)
    {
    case FAM_JAMMA:
    case FAM_NICKTOONS:
        ok = install_jamma(k->jamma, k->family == FAM_NICKTOONS);
        if (ok && (k->jamma == &g_fnf || k->jamma == &g_drift))
        {
            wl_display_set_internal_supported(1); // drawn larger by d3d8to9 (rt_settings)
            wl_display_set_wide_supported(1);     // [Display] ASPECT_RATIO 16:9 and 21:9 (rt_wide_size)
            wl_d3d8_picture_fixes();
            jamma_lamps_install();
        }
        if (ok && k->jamma == &g_superbikes)
        {
            // as Drift's (+0x4c251, the volume change at the buttons' repeat; its menus: VIEW up,
            // TUNES down)
            static const Fix SB_VOLUME[] = {{{0x44c251, {0x68, 0x0f, 0x10, 0x00, 0x00}, 5}, {0xe9, 0x9f, 0x00, 0x00, 0x00}, 5}};
            apply_fixes(SB_VOLUME, 1, "volume buttons kept to the service menu");
        }
        if (ok && k->jamma == &g_fnf)
        {
            // The volume buttons only move through the service menu (with VIEW up, BUTTON 3 down,
            // START enters, TUNES goes back): outside it they do not change the game's volume
            // (+0x41490: VOLUME DOWN, then UP, call the volume change +0x56040; jumped over to its
            // next input; the volume is Windows')
            static const Fix FNF_VOLUME[] = {{{0x4414ac, {0x68, 0x0f, 0x10, 0x00, 0x00}, 5}, {0xe9, 0x81, 0x00, 0x00, 0x00}, 5}};
            apply_fixes(FNF_VOLUME, 1, "volume buttons kept to the service menu");
        }
        if (ok && k->jamma == &g_drift)
        {
            // The volume buttons only move through the service menu (with VIEW up, BUTTON 3 down):
            // outside it they do not change the game's volume (+0x5794d: VOLUME DOWN, then UP held,
            // the volume change +0x6f2e0 at their repeat; jumped over to its next input; the volume is
            // Windows')
            static const Fix DRIFT_VOLUME[] = {{{0x45794d, {0x68, 0x0f, 0x10, 0x00, 0x00}, 5}, {0xe9, 0x9f, 0x00, 0x00, 0x00}, 5}};
            apply_fixes(DRIFT_VOLUME, 1, "volume buttons kept to the service menu");
            // Its reading of the board's switches at the start (+0x459ea0: the networking flag 0x1000
            // from switch 8, the machine ID from 1-3, waiting for the board's answer) not called in
            // this copy (its call at +0x4556ea made NOPs): called again, the link possible
            static const unsigned char nops[5] = {0x90, 0x90, 0x90, 0x90, 0x90}, start[5] = {0x83, 0xec, 0x68, 0x53, 0x56};
            unsigned char call[5] = {0xE8};
            *(int *)(call + 1) = (int)(0x459ea0 - (0x4556ea + 5));
            if (!memcmp(at(0x4556ea), nops, 5) && !memcmp(at(0x459ea0), start, 5))
                put(0x4556ea, call, 5, "reading of the board's switches at the start (called again)");
            static const unsigned char text[6] = {0x55, 0x8b, 0xec, 0x8b, 0x45, 0x08};
            if (!memcmp(at(0x44d290), text, 6))
                wl_hook_code(at(0x44d290), (void *)drift_text, (void **)&oDriftText, "Drift's boot text (not written once destroyed)");
            static const Site calibrate = {0x457240, {0x8b, 0x4c, 0x24, 0x04, 0x33, 0xc0, 0x83, 0xf9, 0x01}, 9};
            if (site_ok(&calibrate))
                wl_hook_code(at(calibrate.va), (void *)drift_calibrate, (void **)&oDriftCalibrate,
                             "Drift's wheel calibration (its steering's missing min byte)");
            // Its screen's size (0x56FC10): the copies' data says 1280x720 or 1920x1080, its menus are
            // drawn for 640x480 in a corner, the 3D over the whole picture; 640x480 as
            // windowsarcadeloader's profile
            unsigned *size = (unsigned *)at(0x56fc10);
            if (size[0] >= 640 && size[0] <= 4096 && size[1] >= 480 && size[1] <= 4096)
            {
                static const unsigned vga[2] = {640, 480};
                wl_log("rawthrills: %s: its screen %ux%u made 640x480 (its menus' size)", g_title, size[0], size[1]);
                put(0x56fc10, vga, 8, "screen size (640x480)");
            }
            else
                wl_log("rawthrills: %s: unexpected screen size at 0x56fc10: left alone", g_title);
        }
        break;
    case FAM_H2O:
        ok = install_h2o();
        break;
    case FAM_SUPERCARS:
        ok = install_supercars();
        if (ok)
            focus_kept(&SC_FOCUS_TABLE);
        break;
    case FAM_SUPERBIKES2:
        ok = install_superbikes2();
        if (ok)
            focus_kept(&SB2_FOCUS_TABLE);
        break;
    case FAM_DIRTYDRIVIN:
        ok = install_dirtydrivin();
        break;
    case FAM_CARS:
        ok = install_cars();
        break;
    case FAM_BATMAN:
        ok = install_batman();
        break;
    case FAM_SNOCROSS:
        ok = install_snocross();
        break;
    }
    if (!ok)
        wl_log("game: %s: its board not emulated (see above)", *title);
    if (k->family == FAM_BATMAN)
        wl_game_use_options("batman"); // the link, the Aime card, ArcServer
    else if (rt_records())
    {
        wl_game_use_options("rtcard"); // the link, the Aime card, ArcServer, the lever's 1st
        wl_game_option_hooks("FIRST_GEAR", rt_first_gear, NULL);
    }
    else if (k->family != FAM_DIRTYDRIVIN)
        wl_game_use_options("link8");
    wl_game_on_settings(rt_settings);
    // The Fast and the Furious, Drift, SuperCars: the physics force feedback (rawthrills_ffb.cpp)
    if (k->jamma == &g_fnf || k->jamma == &g_drift || k->family == FAM_SUPERCARS)
        wl_rtffb_install(k->jamma == &g_fnf ? RTFFB_FNF : k->jamma == &g_drift ? RTFFB_DRIFT : RTFFB_SUPERCARS, g_exe, g_base);
    // a change of its settings (the link, the machine ID) taken at a reboot of the cabinet: the game started again
    wl_system_reboot_restarts();
    const Site *reboot = k->jamma == &g_fnf ? &FNF_REBOOT : k->jamma == &g_superbikes ? &SB_REBOOT : k->family == FAM_SUPERCARS ? &SC_REBOOT
                       : k->family == FAM_SUPERBIKES2                             ? &SB2_REBOOT
                                                                                  : NULL;
    if (reboot && site_ok(reboot))
        redirect(reboot->va, (void *)rt_reboot, "the cabinet's reboot (the game ended, started again)");
    if (wl_patch_iat(GetModuleHandleW(NULL), "USER32.dll", "EnumWindows", (void *)rt_enum_windows, (void **)&oEnumWindows))
        wl_log("game: %s: its EnumWindows sees this process's windows only (another cabinet's on this PC not seen)", *title);
    // D:\ (its audits, settings, calibration, best times): the game's folder, where the known
    // copies keep them (H2Overdrive's Audits.xml and Settings.xml, Nicktoons' audits and prefs,
    // Cars' carscade\version.txt)
    char folder[MAX_PATH * 2];
    int n = WideCharToMultiByte(CP_ACP, 0, exePath, (int)(base - exePath), folder, sizeof folder - 2, NULL, NULL);
    n = n > 0 ? n : 0;
    if (n > 3 && folder[n - 1] == '\\')
        n--;
    folder[n] = 0;
    wl_files_redirect("D:", folder);
    wl_log("game: %s: D:\\ is %s", *title, folder);
    return 1;
}

#else
int wl_game_rawthrills(const wchar_t *, const char **, const char **)
{
    return 0; // the games are 32 bits
}
#endif
