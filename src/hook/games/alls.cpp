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

// Sega ALLS: Sega World Drivers Championship (App\Todoroki\WindowsNoEditor, x64, Unreal Engine 4).
// Two programs: AMDaemon\amdaemon.exe, the platform's service (keychip, I/O board, card reader,
// network, credits), and Todoroki\Binaries\Win64\Todoroki-Win64-Shipping.exe, the game, which
// talks to it through shared memory ("amdipc_..." mutexes). Both run under windowsloader with
// this module. What amdaemon finds of the cabinet, as segatools gives it (common/platform,
// Unlicense; its keys and values, not its code):
// - the registry's HKLM\SYSTEM\SEGA\SystemProperty: the platform (static), the keychip's
//   identity (keychip), the system's loader (Master), the drives' letters (mount);
// - the keychip's driver, \??\FddDriver, its requests by DeviceIoControl;
// - the cabinet's drives: D: and Y: (the game's data, Y:\SDDS), E: (AMFS, the system's files),
//   folders of the copy (D, Y and AMFS beside game.bat).
// The network services the cabinet reaches, ALL.Net, Aime and the game's title server, are played
// on this PC (allnet.cpp). The launcher starts the game with -launch=MiniCabinet and amdaemon with
// its settings for a cabinet alone (launcher.cpp).
// Initial D THE ARCADE (SDGT, x64, Unreal Engine 4) the same way, as segatools' idachook has it
// (Unlicense; its devices and values, not its code): DAC\AMDaemon\amdaemon.exe and
// DAC\WindowsNoEditor\GameProject\Binaries\Win64\GameProject-Win64-Shipping.exe; the IO4 board
// with an H shifter, the Aime reader on COM3 (837-15286, or 837-15396 with DIP switch 2), the motor
// board 838-15069 on COM1, the LED board 837-15070 on COM2; its DIP switches and free play in
// AMFS\sysfile.dat; the game and its IndRun.dll plugin given a cabinet's answers to their PC checks.

#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <wchar.h>

#include "display.h"
#include "servoboard.h"
#include "settings.h"
#include "filecrc.h"
#include "game.h"
#include "link.h"
#include "hooks.h"
#include "inputs.h"
#include "jvs.h"
#include "lang.h"
#include "log.h"
#include "nfcreader.h"
#include "vscreen.h"
#include "outputs.h"
#include "vdev.h"
#include "vhid.h"

// The games, on two of amdaemon's platforms. Sega Nu's, Initial D Arcade Stage Zero: the game and
// amdaemon side by side in the copy's folder, its drives in TeknoParrot\Y and TeknoParrot\AMFS
// (the known copy), its I/O board a JVS one through the \\.\mxjvs driver
struct AllsGame
{
    const wchar_t *exe; // the game's program
    const char *name, *title;
    const char *gameId, *platformId, *platformName; // the keychip's (segatools' platform_hook_init)
    int nu;
    const char *aimePort, *aimeHardware; // the card reader: its port, its model
    unsigned char aimeFirmware;          // its firmware's version, as amdaemon's firmware file (no update)
};

static const AllsGame g_games[] = {
    {L"Todoroki-Win64-Shipping.exe", "swdc", "Sega World Drivers Championship", "SDDS", "ACA4", "ALLS MX2.1", 0, "COM3", "837-15396", 0x94},
    {L"InitialD0_DX11_Nu.exe", "idz", "Initial D Arcade Stage Zero", "SDDF", "AAV2", "Nu 1.1", 1, "COM10", "837-15286", 0x92},
    {L"GameProject-Win64-Shipping.exe", "idac", "Initial D THE ARCADE", "SDGT", "ACA4", "ALLS MX2.1", 0, "COM3", "837-15286", 0x92},
};
static const AllsGame *g_game;
#define IS_IDAC (g_game == &g_games[2])
// THE ARCADE's reader, as its DIP switch 2 (the cabinet's type) gives it: SWDC's 837-15396 (firmware
// 94, update_15396_6728_94.bin) when on, Initial D Zero's 837-15286 (92) when off
static int g_idacGen3;

static wchar_t g_root[MAX_PATH]; // the copy's folder, where game.bat is (Nu: the game's)

// ------------------------------------------------------------------------------
// The registry: HKLM\SYSTEM\SEGA\SystemProperty (segatools' platform/misc.c and nusec.c)
// ------------------------------------------------------------------------------

static void system_property(void)
{
    const DWORD cpuError = 100, cpuWarning = 95, loaders = 1, model = (DWORD)(g_game->platformId[3] - '0'), region = 1, flag = 0x64;
    static const unsigned char server[4] = {192, 168, 172, 0}, server6[16] = {0};
    // segatools' default, 16 characters (amSerialIdConvert); KEYCHIP's written over it (keychip.cpp)
    static const char keychipId[17] = "A69E-01A88888888";
    static const WlRegValue root[] = {{"OSVersion", REG_SZ, "0_0_0", 0}};
    const WlRegValue stat[] = {
        {"CpuTempError", REG_DWORD, &cpuError, 4},
        {"CpuTempWarning", REG_DWORD, &cpuWarning, 4},
        {"PlatformId", REG_SZ, g_game->platformId, 0},
        {"PlatformName", REG_SZ, g_game->platformName, 0},
    };
    const WlRegValue master[] = {{"AppLoaderCount", REG_DWORD, &loaders, 4}};
    const WlRegValue keychip[] = {
        {"gameId", REG_BINARY, g_game->gameId, 4},
        {"keychipId", REG_BINARY, keychipId, 16},
        {"modelType", REG_DWORD, &model, 4},
        {"platformId", REG_BINARY, g_game->platformId, 3},
        {"region", REG_DWORD, &region, 4},
        {"serverIpIpv4", REG_BINARY, server, 4},
        {"serverIpIpv6", REG_BINARY, server6, 16},
        {"systemFlag", REG_DWORD, &flag, 4},
    };
    wl_registry_add_key("SYSTEM\\SEGA", NULL, 0);
    wl_registry_add_key("SYSTEM\\SEGA\\SystemProperty", root, 1);
    wl_registry_add_key("SYSTEM\\SEGA\\SystemProperty\\static", stat, 4);
    wl_registry_add_key("SYSTEM\\SEGA\\SystemProperty\\Master", master, 1);
    wl_registry_add_key("SYSTEM\\SEGA\\SystemProperty\\keychip", keychip, 8);
    static const WlRegValue mount[] = {{"AMFS", REG_SZ, "E:\\", 0}, {"APPDATA", REG_SZ, "Y:\\", 0}};
    wl_registry_add_key("SYSTEM\\SEGA\\SystemProperty\\mount", mount, 2);

    // The display's driver, a DLL amdaemon loads by the name given here: "$amvideo", played by
    // windowsloader (its amDllVideo* functions below, by ordinal; segatools' platform/amvideo.c);
    // the screens' settings
    static const WlRegValue video[] = {{"name", REG_SZ, "$amvideo", 0}, {"name_x86", REG_SZ, "$amvideo", 0}};
    wl_registry_add_key("SYSTEM\\SEGA\\SystemProperty\\amVideo", video, 2);
    static const DWORD one = 1, zero = 0;
    static const WlRegValue display[] = {
        {"monitor_setting_1", REG_SZ, "0", 0}, {"monitor_setting_2", REG_SZ, "0", 0}, {"port_1", REG_DWORD, &one, 4},
        {"port_2", REG_DWORD, &one, 4},        {"port_3", REG_DWORD, &one, 4},        {"port_4", REG_DWORD, &one, 4},
        {"port_5", REG_DWORD, &one, 4},        {"port_6", REG_DWORD, &one, 4},        {"port_7", REG_DWORD, &one, 4},
        {"port_8", REG_DWORD, &one, 4},        {"resolution_1", REG_SZ, "1920x1080", 0}, {"resolution_2", REG_SZ, "1920x1080", 0},
        {"use_segatiming", REG_DWORD, &zero, 4},
    };
    wl_registry_add_key("SYSTEM\\SEGA\\SystemProperty\\sgsetdisplaysetting", NULL, 0);
    wl_registry_add_key("SYSTEM\\SEGA\\SystemProperty\\sgsetdisplaysetting\\CurrentSetting", display, 13);
}

// The display driver's functions: the PC's display is left as it is
static int video_open(void *context)
{
    wl_log("amvideo: open");
    return 0;
}

static int video_close(void *context)
{
    return 0;
}

static int video_set_resolution(void *context, void *settings)
{
    wl_log("amvideo: resolution asked, the PC's display left alone");
    return 0;
}

static int video_bios_version(void *context, char *version, unsigned size)
{
    if (version && size)
        snprintf(version, size, "%s", "01.02.03.04.05");
    return 0;
}

static const WlVirtualDllFunction g_amvideo[] = {
    {"amDllVideoOpen", 1, (void *)video_open},
    {"amDllVideoClose", 2, (void *)video_close},
    {"amDllVideoSetResolution", 3, (void *)video_set_resolution},
    {"amDllVideoGetVBiosVersion", 4, (void *)video_bios_version},
};

// ------------------------------------------------------------------------------
// The keychip's driver (segatools' platform/nusec.c): requests CTL_CODE(0x22, function,
// METHOD_BUFFERED), little-endian 32-bit values in and out
// ------------------------------------------------------------------------------

static LONG g_playCount;
static LONG g_playLimit = 1024;
static LONG g_nearFull = (1 << 16) + 512; // billing type 1, threshold

static BOOL put32(void *out, DWORD outSize, DWORD *returned, DWORD value)
{
    if (!out || outSize < 4)
        return FALSE;
    *(DWORD *)out = value;
    *returned = 4;
    return TRUE;
}

static BOOL keychip_ioctl(DWORD code, const void *in, DWORD inSize, void *out, DWORD outSize, DWORD *returned)
{
    DWORD fn = (code >> 2) & 0xFFF;
    *returned = 0;
    static unsigned logged[0x100];
    if ((code >> 16) == 0x22 && fn >= 0x800 && fn < 0x900 && logged[fn - 0x800]++ < 3)
        wl_log("keychip: request 0x%03lx (%lu bytes in, %lu out)", fn, inSize, outSize);
    DWORD v = in && inSize >= 4 ? *(const DWORD *)in : 0;
    switch (fn)
    {
    case 0x845: // ping
        return TRUE;
    case 0x854: // play count
        return put32(out, outSize, returned, (DWORD)g_playCount);
    case 0x855: // play count added
        return put32(out, outSize, returned, (DWORD)InterlockedAdd(&g_playCount, (LONG)v));
    case 0x881: // play limit
        return put32(out, outSize, returned, (DWORD)g_playLimit);
    case 0x882:
        g_playLimit = (LONG)v;
        return put32(out, outSize, returned, v);
    case 0x883: // near full
        return put32(out, outSize, returned, (DWORD)g_nearFull);
    case 0x884:
        g_nearFull = (LONG)v;
        return put32(out, outSize, returned, v);
    case 0x862: // trace log erased
    case 0x863:
        return TRUE;
    case 0x864: // a trace log record (60 bytes) kept: accepted, not stored
        return TRUE;
    case 0x866: // trace log state: none
        if (!out || outSize < 8)
            return FALSE;
        ((DWORD *)out)[0] = 0;
        ((DWORD *)out)[1] = 0;
        *returned = 8;
        return TRUE;
    case 0x867: // NVRAM records available
        return put32(out, outSize, returned, 7154);
    case 0x893: // NVRAM geometry: 10 of 4096 addresses
        if (!out || outSize < 8)
            return FALSE;
        ((DWORD *)out)[0] = 10;
        ((DWORD *)out)[1] = 4096;
        *returned = 8;
        return TRUE;
    default:
        SetLastError(ERROR_INVALID_FUNCTION);
        return FALSE;
    }
}

static const WlVirtualDevice g_keychip = {"\\??\\FddDriver", keychip_ioctl, NULL, NULL, NULL, NULL}; // its NT name

// ------------------------------------------------------------------------------
// The board's hardware monitor (segatools' platform/hwmon.c): the CPU's temperature only
// ------------------------------------------------------------------------------

static BOOL hwmon_ioctl(DWORD code, const void *in, DWORD inSize, void *out, DWORD outSize, DWORD *returned)
{
    *returned = 0;
    if (code != 0x80006000 || !out || outSize < 4) // CTL_CODE(0x8000, 0x800, METHOD_BUFFERED, FILE_READ_ACCESS)
    {
        SetLastError(ERROR_INVALID_FUNCTION);
        return FALSE;
    }
    *(DWORD *)out = 52;
    *returned = 4;
    return TRUE;
}

static const WlVirtualDevice g_hwmon = {"\\\\.\\sghwmonitor", hwmon_ioctl, NULL, NULL, NULL, NULL};

// ------------------------------------------------------------------------------
// The I/O board, Sega 837-15257 "IO4", USB HID (segatools' board/io4.c and games/swdchook/io4.c):
// 64-byte reports. In, ID 01: 8 ADCs (16 bits: the wheel, 0x8000 in the middle and more to the
// right, the accelerator, the brake), 4 rotary encoders, 2 coin counters (the coins << 8), the
// switches of two players (16 bits each), the board's status. Out, ID 10: a command and its data
// (01 and 02 set the board up: status 0x30; 03 clears its status; 04 the lamps). amdaemon finds it
// by its product string. SWDC's switches (amdaemon's config.json): player 1 bit 9 Test, 7 Start,
// 6 Service, 5..2 up, down, left, right, 1 view change; player 2 bits 15..12 the wheel's blue,
// green, red and yellow buttons, 1 and 0 the paddles.
// ------------------------------------------------------------------------------

enum
{
    IN_STEERING,
    IN_GAS,
    IN_BRAKE,
    IN_COIN,
    IN_TEST,
    IN_SERVICE,
    IN_START,
    IN_VIEW,
    IN_UP,
    IN_DOWN,
    IN_LEFT,
    IN_RIGHT,
    IN_PADDLE_LEFT,
    IN_PADDLE_RIGHT,
    IN_BLUE,
    IN_GREEN,
    IN_RED,
    IN_YELLOW,
    IN_CARD,
    IN_COUNT
};

// controls.ini's names shared with the other games, so that one controls.ini binds them all: the
// wheel's four colours are the view buttons of the same colours
static WlInput g_inputs[IN_COUNT] = {
    {"Steering", "P1_Steer", WL_INPUT_AXIS, 0, 0xFFFF, 0x8000},
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 0, 0xFFFF, 0},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 0, 0xFFFF, 0},
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0},
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},
    {"Start", "P1_Start", WL_INPUT_SWITCH, 0, 1, 0},
    {"ViewChange", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"Up", "SelectUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"Down", "SelectDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Left", "SelectLeft", WL_INPUT_SWITCH, 0, 1, 0},
    {"Right", "SelectRight", WL_INPUT_SWITCH, 0, 1, 0},
    {"PaddleLeft", "GearDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"PaddleRight", "GearUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"Blue", "View2", WL_INPUT_SWITCH, 0, 1, 0},
    {"Green", "View4", WL_INPUT_SWITCH, 0, 1, 0},
    {"Red", "View1", WL_INPUT_SWITCH, 0, 1, 0},
    {"Yellow", "View3", WL_INPUT_SWITCH, 0, 1, 0},
    {"Card", "P1_Card", WL_INPUT_SWITCH, 0, 1, 0},
};

static const struct
{
    int input, player, bit;
} g_switches[] = {
    {IN_TEST, 0, 9}, {IN_START, 0, 7}, {IN_SERVICE, 0, 6}, {IN_UP, 0, 5}, {IN_DOWN, 0, 4}, {IN_LEFT, 0, 3}, {IN_RIGHT, 0, 2},
    {IN_VIEW, 0, 1}, {IN_BLUE, 1, 15}, {IN_GREEN, 1, 14}, {IN_RED, 1, 13}, {IN_YELLOW, 1, 12}, {IN_PADDLE_LEFT, 1, 1}, {IN_PADDLE_RIGHT, 1, 0},
};

static volatile LONG g_io4Status = 0x30; // already up: amdaemon often skips commands 01/02
static LONG g_coins;
static int g_coinWas;

static void put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

// The inputs are the game's process's (its controllers, the agent, the settings menu): it copies them
// every 2 ms into a shared memory that amdaemon's board reads; without the game there (amdaemon
// alone), the board reads amdaemon's own table. The lamps go the other way: amdaemon's board writes
// them there, the game's process sends them to the network outputs
#define SHARED_INPUTS L"Local\\windowsloader-alls-inputs"
#define SHARED_MAX 32

struct SharedInputs
{
    volatile LONG writer; // the game's process id, 0 before it writes
    volatile LONG raw[SHARED_MAX];
    volatile LONG lamps; // the board's general outputs, command 04's first 4 bytes (byte 0 in bits 0-7)
    volatile LONG races; // Initial D Zero: the races made so far, as the game's traces say (idz_race_trace)
};

// The game's table of inputs: SWDC's (g_inputs) or Initial D Zero's (g_idzInputs)
static WlInput *g_table;
static int g_tableCount;
static int g_lampBytes = 2; // the board's general outputs, 8 a byte: the IO4's 14, Initial D Zero's JVS board's 20

// The 14 general outputs ("GOUT=14"), as a JVS board's: lamp n is bit 7 - n % 8 of byte n / 8.
// In the attract mode the game lights lamp 0 and puts it out as Start is pressed: probably Start's
#define IO4_LAMPS 14
static const char *const g_io4LampNames[IO4_LAMPS] = {WL_N("Start (semble-t-il)")};
// Sega World Drivers Championship's, as its OUTPUT TEST lights them one by one
static const char *const g_swdcLampNames[IO4_LAMPS] = {"START BUTTON", "VIEW CHANGE", NULL, NULL, NULL, NULL, "UP BUTTON",
                                                       "DOWN BUTTON", "LEFT BUTTON", "RIGHT BUTTON"};
static const char *const g_swdcLampOutputs[IO4_LAMPS] = {"LampStart", "LampView1", NULL, NULL, NULL, NULL, "LampUp",
                                                         "LampDown", "LampLeft", "LampRight"};

static SharedInputs *g_shared;

static SharedInputs *shared_inputs(void)
{
    if (!g_shared)
    {
        HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(SharedInputs), SHARED_INPUTS);
        if (map)
            g_shared = (SharedInputs *)MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedInputs));
    }
    return g_shared;
}

static DWORD WINAPI inputs_writer(void *unused)
{
    SharedInputs *s = shared_inputs();
    if (!s)
        return 0;
    InterlockedExchange(&s->writer, (LONG)GetCurrentProcessId());
    wl_log("alls: the inputs go to amdaemon's I/O board (shared memory)");
    for (;;)
    {
        for (int i = 0; i < g_tableCount; i++)
            InterlockedExchange(&s->raw[i], (LONG)wl_input_get(&g_table[i]));
        unsigned lamps = (unsigned)s->lamps;
        for (int i = 0; i < g_lampBytes; i++)
            wl_outputs_gpo(i, (unsigned char)(lamps >> 8 * i)); // for BackForceFeeder ([Outputs] OUTPUTS_NETWORK)
        Sleep(2);
    }
}

static int input_raw(int i)
{
    SharedInputs *s = g_shared ? g_shared : shared_inputs();
    return s && s->writer ? (int)s->raw[i] : wl_input_get(&g_table[i]);
}

static int g_idacIo4; // THE ARCADE's switches (idac_io4_input)
static void idac_io4_input(unsigned char *r);

static void io4_input(unsigned char *r, int length)
{
    if (length < 64)
        return;
    if (g_idacIo4)
    {
        idac_io4_input(r);
        return;
    }
    r[0] = 0x01;
    put16(r + 1, (unsigned)input_raw(IN_STEERING));
    put16(r + 3, (unsigned)input_raw(IN_GAS));
    put16(r + 5, (unsigned)input_raw(IN_BRAKE));
    int coin = input_raw(IN_COIN);
    if (coin && !g_coinWas)
        InterlockedIncrement(&g_coins);
    g_coinWas = coin;
    put16(r + 25, (unsigned)(g_coins << 8));
    unsigned buttons[2] = {0, 0};
    for (int i = 0; i < (int)(sizeof g_switches / sizeof g_switches[0]); i++)
        if (input_raw(g_switches[i].input))
            buttons[g_switches[i].player] |= 1u << g_switches[i].bit;
    put16(r + 29, buttons[0]);
    put16(r + 31, buttons[1]);
    r[33] = (unsigned char)g_io4Status;
    // The switches as the board reports them, each change (the first 60): what the game is given
    static unsigned was = 0xFFFFFFFFu;
    static int told;
    unsigned now = buttons[0] | buttons[1] << 16;
    if (now != was && told < 60)
    {
        told++;
        wl_log("io4: switches player 1 %04x, player 2 %04x (Start %s), wheel %04x, accelerator %04x, brake %04x", buttons[0], buttons[1],
               (buttons[0] & 0x80) ? "pressed" : "up", (unsigned)input_raw(IN_STEERING) & 0xFFFF, (unsigned)input_raw(IN_GAS) & 0xFFFF,
               (unsigned)input_raw(IN_BRAKE) & 0xFFFF);
    }
    was = now;
}

static void io4_output(const unsigned char *r, int length)
{
    if (length < 2 || r[0] != 0x10)
        return;
    static unsigned logged[256];
    if (logged[r[1]]++ < 3)
        wl_log_hex("io4: command", r, length < 8 ? length : 8);
    switch (r[1])
    {
    case 0x01: // communication timeout
    case 0x02: // sampling count
        g_io4Status = 0x30;
        break;
    case 0x03: // board status cleared
        g_io4Status = 0x00;
        break;
    case 0x04: // the general outputs (lamps), to the game's process
        if (length >= 6)
        {
            SharedInputs *s = g_shared ? g_shared : shared_inputs();
            if (s)
                InterlockedExchange(&s->lamps, (LONG)(r[2] | r[3] << 8 | r[4] << 16 | (unsigned)r[5] << 24));
        }
        break;
    default: // 05 PWM, 41 unique outputs: not shown
        break;
    }
}

static const WlVirtualHid g_io4 = {
    "\\\\?\\hid#vid_0ca3&pid_0021#7&1a2b3c4d&0&0000#{4d1e55b2-f16f-11cf-88cb-001111000030}",
    0x0CA3,
    0x0021,
    0x0100,
    0xFFA0, // vendor defined
    0x0001,
    64,
    1, // a report a millisecond: amdaemon finds one waiting at each of its reads
    io4_input,
    L"SEGA",
    L"I/O CONTROL BD;15257;01;90;1831;6679A;00;GOUT=14_ADIN=8,E_ROTIN=4_COININ=2_SWIN=2,E_UQ1=41,6",
    64,
    io4_output,
    1,
};

// ------------------------------------------------------------------------------
// Sega Nu's I/O board (Initial D Arcade Stage Zero): a JVS one, Sega 837-14572, reached through
// the \\.\mxjvs driver (amdaemon's amJvsInitEx; segatools' amex/jvs.c and games/idzhook/jvs.c).
// As amdaemon's config.json reads it: Test the system byte's bit 7; player 1's byte 0 bit 7 Start,
// 6 Service, 5 to 2 up, down, left and right (the menus), 1 the view; player 2's byte 0 bits 5 to 2
// the 6-speed H shifter's up, down, left and right; analog 0 the wheel, 1 the accelerator, 2 the
// brake.
// ------------------------------------------------------------------------------

enum
{
    IDZ_STEERING,
    IDZ_GAS,
    IDZ_BRAKE,
    IDZ_COIN,
    IDZ_TEST,
    IDZ_SERVICE,
    IDZ_START,
    IDZ_VIEW,
    IDZ_UP,
    IDZ_DOWN,
    IDZ_LEFT,
    IDZ_RIGHT,
    IDZ_GEAR1,
    IDZ_GEAR_UP = IDZ_GEAR1 + 6,
    IDZ_GEAR_DOWN,
    IDZ_CARD, // P1_Card: the Aime card held on the reader
    IDZ_MENU_UP, // UP to RIGHT from MenuUp... too (the d-pad by default): SelectUp... are also read
    IDZ_MENU_DOWN, // with View1 to View4 by SWDC (its colour buttons), the d-pad would press both there
    IDZ_MENU_LEFT,
    IDZ_MENU_RIGHT,
    IDZ_COUNT
};

// The pedals within 0..0x3000: the game's INPUT TEST shows 0..255 for 0..0x3000 and holds 255 above
// (a cabinet's potentiometers turn that far only)
static WlInput g_idzInputs[IDZ_COUNT] = {
    {"Steering", "P1_Steer", WL_INPUT_AXIS, 0, 0xFFFF, 0x8000},
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 0, 0x3000, 0},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 0, 0x3000, 0},
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0},
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},
    {"Start", "P1_Start", WL_INPUT_SWITCH, 0, 1, 0},
    {"ViewChange", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"Up", "SelectUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"Down", "SelectDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Left", "SelectLeft", WL_INPUT_SWITCH, 0, 1, 0},
    {"Right", "SelectRight", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear1", "Gear1", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear2", "Gear2", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear3", "Gear3", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear4", "Gear4", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear5", "Gear5", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear6", "Gear6", WL_INPUT_SWITCH, 0, 1, 0},
    {"GearUp", "GearUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"GearDown", "GearDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Card", "P1_Card", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuUp", "MenuUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuDown", "MenuDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuLeft", "MenuLeft", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuRight", "MenuRight", WL_INPUT_SWITCH, 0, 1, 0},
};

static const struct
{
    int input;
    unsigned short bit;
} g_idzSwitches[] = {{IDZ_START, 0x8000},   {IDZ_SERVICE, 0x4000},   {IDZ_UP, 0x2000},       {IDZ_DOWN, 0x1000},
                     {IDZ_LEFT, 0x0800},    {IDZ_RIGHT, 0x0400},     {IDZ_VIEW, 0x0200},     {IDZ_MENU_UP, 0x2000},
                     {IDZ_MENU_DOWN, 0x1000}, {IDZ_MENU_LEFT, 0x0800}, {IDZ_MENU_RIGHT, 0x0400}};

// The H shifter's gear, 0 (neutral) to 6, on player 2's byte 0: 1 up and left, 2 down and left, 3 up,
// 4 down, 5 up and right, 6 down and right. A real lever stays in its gear: the gear here is kept,
// chosen by Gear1..Gear6 or stepped by GearUp / GearDown. Each race starts in 1st, not in the gear the
// last one ended in: the game's process counts the races made (idz_race_trace), amdaemon reads them here
// From one gear straight to another (GearUp / GearDown, Gear1 to Gear6 pressed in turn) the bits go
// through neutral first, as a real lever does: Initial D 8 takes no change of gate without it
// (ringedge.cpp), Zero is given the same
static unsigned short idz_through_neutral(unsigned short want)
{
    static unsigned short out;
    static int waiting;
    static DWORD until;
    if (want == out)
    {
        waiting = 0;
        return out;
    }
    if (out && want)
    {
        DWORD now = GetTickCount();
        if (!waiting)
        {
            waiting = 1;
            until = now + 80;
        }
        if ((LONG)(now - until) < 0)
            return 0;
    }
    waiting = 0;
    out = want;
    return out;
}

static unsigned short idz_shifter(void)
{
    static int gear, was[8], hLever;
    static LONG races;
    SharedInputs *s = g_shared ? g_shared : shared_inputs();
    int raceStart = 0;
    if (s && s->races != races)
    {
        races = s->races;
        raceStart = 1;
    }
    int held = 0, released = 0;
    for (int i = 0; i < 8; i++)
    {
        int now = input_raw(IDZ_GEAR1 + i);
        if (i < 6 && now)
            held = i + 1;
        if (i < 6 && !now && was[i])
            released = 1;
        if (now && !was[i])
        {
            if (i < 6)
                gear = i + 1;
            else if (i == 6 && gear < 6)
                gear++;
            else if (i == 7 && gear > 0)
                gear--;
        }
        was[i] = now;
    }
    // A real H lever's gear buttons are held while in gear: all of them let go, it is in neutral. A
    // race starts in the lever's gear (neutral when it is there), or 1st when there is no real lever
    if (released && !held)
    {
        gear = 0;
        hLever = 1;
    }
    if (raceStart)
        gear = held ? held : hLever ? 0 : 1;
    static const unsigned short bits[7] = {0, 0x2800, 0x1800, 0x2000, 0x1000, 0x2400, 0x1400};
    return idz_through_neutral(bits[gear]);
}

static void idz_jvs_state(WlJvsState *s)
{
    memset(s, 0, sizeof *s);
    s->system = input_raw(IDZ_TEST) ? 0x80 : 0;
    for (int i = 0; i < (int)(sizeof g_idzSwitches / sizeof g_idzSwitches[0]); i++)
        if (input_raw(g_idzSwitches[i].input))
            s->player[0] |= g_idzSwitches[i].bit;
    s->player[1] = idz_shifter();
    int coin = input_raw(IDZ_COIN);
    if (coin && !g_coinWas)
        InterlockedIncrement(&g_coins);
    g_coinWas = coin;
    s->coins[0] = (unsigned short)g_coins;
    s->analog[0] = (unsigned short)input_raw(IDZ_STEERING);
    s->analog[1] = (unsigned short)input_raw(IDZ_GAS);
    s->analog[2] = (unsigned short)input_raw(IDZ_BRAKE);
}

// Initial D THE ARCADE's IO4 (segatools' games/idachook/io4.c): player 1's switches as SWDC's (Test
// bit 9, Start 7, Service 6, up, down, left, right 5 to 2, the view 1), the H shifter on player 2's
// bits 5 to 2 as Initial D Zero's (1 up and left...), the wheel and the pedals on ADCs 0 to 2, each
// 16 bits
static WlInput g_idacInputs[IDZ_COUNT] = {
    {"Steering", "P1_Steer", WL_INPUT_AXIS, 0, 0xFFFF, 0x8000},
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 0, 0xFFFF, 0},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 0, 0xFFFF, 0},
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0},
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},
    {"Start", "P1_Start", WL_INPUT_SWITCH, 0, 1, 0},
    {"ViewChange", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"Up", "SelectUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"Down", "SelectDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Left", "SelectLeft", WL_INPUT_SWITCH, 0, 1, 0},
    {"Right", "SelectRight", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear1", "Gear1", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear2", "Gear2", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear3", "Gear3", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear4", "Gear4", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear5", "Gear5", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear6", "Gear6", WL_INPUT_SWITCH, 0, 1, 0},
    {"GearUp", "GearUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"GearDown", "GearDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Card", "P1_Card", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuUp", "MenuUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuDown", "MenuDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuLeft", "MenuLeft", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuRight", "MenuRight", WL_INPUT_SWITCH, 0, 1, 0},
};

static void idac_io4_input(unsigned char *r)
{
    r[0] = 0x01;
    put16(r + 1, (unsigned)input_raw(IDZ_STEERING));
    put16(r + 3, (unsigned)input_raw(IDZ_GAS));
    put16(r + 5, (unsigned)input_raw(IDZ_BRAKE));
    int coin = input_raw(IDZ_COIN);
    if (coin && !g_coinWas)
        InterlockedIncrement(&g_coins);
    g_coinWas = coin;
    put16(r + 25, (unsigned)(g_coins << 8));
    static const struct
    {
        int input, bit;
    } map[] = {{IDZ_TEST, 9},    {IDZ_START, 7},     {IDZ_SERVICE, 6},   {IDZ_UP, 5},         {IDZ_DOWN, 4},     {IDZ_LEFT, 3},
               {IDZ_RIGHT, 2},   {IDZ_VIEW, 1},      {IDZ_MENU_UP, 5},   {IDZ_MENU_DOWN, 4},  {IDZ_MENU_LEFT, 3}, {IDZ_MENU_RIGHT, 2}};
    unsigned p1 = 0;
    for (int i = 0; i < (int)(sizeof map / sizeof map[0]); i++)
        if (input_raw(map[i].input))
            p1 |= 1u << map[i].bit;
    put16(r + 29, p1);
    put16(r + 31, (unsigned)(idz_shifter() >> 8)); // Initial D Zero's JVS bits 13 to 10 are IO4's 5 to 2
    r[33] = (unsigned char)g_io4Status;
}

// The board's general outputs, from amdaemon to the game's process (inputs_writer), which sends them to
// the network outputs; each change logged, the first 60, to find which lamp is which
#define IDZ_LAMPS 20
static void idz_jvs_output(const unsigned char *data, int length)
{
    unsigned lamps = 0;
    for (int i = 0; i < length && i < 4; i++)
        lamps |= (unsigned)data[i] << 8 * i;
    SharedInputs *s = g_shared ? g_shared : shared_inputs();
    if (s)
        InterlockedExchange(&s->lamps, (LONG)lamps);
    static unsigned last;
    static int logged;
    if (lamps != last && logged++ < 60)
        wl_log("idz: general outputs %02x %02x %02x", lamps & 0xFF, lamps >> 8 & 0xFF, lamps >> 16 & 0xFF);
    last = lamps;
}

static WlJvsBoard g_idzJvs = {"\\\\.\\mxjvs", "SEGA ENTERPRISES,LTD.;I/O BD JVS;837-14572;Ver1.00;2005/10", 2, 2, 2, 8, 10, IDZ_LAMPS, idz_jvs_state, idz_jvs_output};

// ------------------------------------------------------------------------------
// Sega Nu's AMEX board (segatools' amex/sram.c, eeprom.c, ds.c and gpio.c), found by its device
// interfaces; each driver tells its version (0x80006000: 0x0100):
// - the battery-backed SRAM, 512 KB kept in wl_sram.bin beside the game (in the write folder when
//   there is one), read and written as a disk of 4-byte sectors;
// - the EEPROM, 8 KB kept in wl_eeprom.bin, a disk of 7 KB in 1-byte sectors;
// - the DS chip, the board's identity: a 32-byte record (its CRC-32, the region, the serial
//   number), whatever the sector read;
// - the GPIO: the DIP switches (1 on: the first cabinet, whose settings are
//   configDHCP_Final_EX_ST1.json), the board's two push buttons (Test and Service: those of the
//   JVS board are used), its LEDs.
// ------------------------------------------------------------------------------

static const GUID g_sramGuid = {0x741B5FCA, 0x4635, 0x4443, {0xA7, 0xA0, 0x57, 0xCA, 0x7B, 0x50, 0x6A, 0x49}};
static const GUID g_eepromGuid = {0xB7970F0C, 0x31C4, 0x45FF, {0x96, 0x18, 0x0A, 0x24, 0x00, 0x94, 0xB2, 0x71}};
static const GUID g_dsGuid = {0x279A9F67, 0x348F, 0x41C9, {0xA4, 0xC4, 0xDF, 0xDB, 0x8A, 0xE8, 0xE5, 0xE0}};
static const GUID g_gpioGuid = {0xE9A26688, 0xF522, 0x44FA, {0xBF, 0xEE, 0x59, 0xDD, 0x16, 0x15, 0x56, 0x6C}};
static const GUID g_jvsGuid = {0xDB6BBB45, 0xCC96, 0x4288, {0xAA, 0x00, 0x6C, 0x00, 0xD7, 0x67, 0xBD, 0xBF}};

struct NvFile
{
    const wchar_t *name;
    LONGLONG size;
    HANDLE file;
};

static NvFile g_sramNv = {L"wl_sram.bin", 0x80000, INVALID_HANDLE_VALUE};
static NvFile g_eepromNv = {L"wl_eeprom.bin", 0x2000, INVALID_HANDLE_VALUE};

static HANDLE nv_file(NvFile *nv)
{
    if (nv->file == INVALID_HANDLE_VALUE)
    {
        wchar_t path[MAX_PATH], buf[MAX_PATH * 2]; // the write folder's path past MAX_PATH: \\?\...
        swprintf(path, MAX_PATH, L"%s\\%s", g_root, nv->name);
        const wchar_t *at = wl_files_write_path(path, buf, MAX_PATH * 2); // with --write-dir, the game's folder untouched
        wl_busy_enter();
        nv->file = CreateFileW(at, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
        LARGE_INTEGER size;
        if (nv->file != INVALID_HANDLE_VALUE && GetFileSizeEx(nv->file, &size) && size.QuadPart < nv->size)
        {
            LARGE_INTEGER end;
            end.QuadPart = nv->size;
            SetFilePointerEx(nv->file, end, NULL, FILE_BEGIN);
            SetEndOfFile(nv->file);
        }
        wl_busy_leave();
    }
    return nv->file;
}

static BOOL nv_io(NvFile *nv, void *buffer, DWORD size, DWORD *done, LONGLONG offset, int write)
{
    HANDLE f = nv_file(nv);
    *done = 0;
    if (f == INVALID_HANDLE_VALUE || offset >= nv->size)
        return f != INVALID_HANDLE_VALUE;
    if (offset + size > nv->size)
        size = (DWORD)(nv->size - offset);
    OVERLAPPED ov;
    memset(&ov, 0, sizeof ov);
    ov.Offset = (DWORD)offset;
    wl_busy_enter();
    BOOL ok = write ? WriteFile(f, buffer, size, done, &ov) : ReadFile(f, buffer, size, done, &ov);
    wl_busy_leave();
    return ok;
}

static BOOL sram_read(void *buffer, DWORD size, DWORD *read, LONGLONG offset)
{
    return nv_io(&g_sramNv, buffer, size, read, offset, 0);
}

static BOOL sram_write(const void *buffer, DWORD size, DWORD *written, LONGLONG offset)
{
    return nv_io(&g_sramNv, (void *)buffer, size, written, offset, 1);
}

static BOOL eeprom_read(void *buffer, DWORD size, DWORD *read, LONGLONG offset)
{
    return nv_io(&g_eepromNv, buffer, size, read, offset, 0);
}

static BOOL eeprom_write(const void *buffer, DWORD size, DWORD *written, LONGLONG offset)
{
    return nv_io(&g_eepromNv, (void *)buffer, size, written, offset, 1);
}

// The version, the geometry (cylinders x tracks x sectors of n bytes), the DS's setup (0x80006004)
static BOOL amex_ioctl(DWORD code, void *out, DWORD outSize, DWORD *returned, LONGLONG cylinders, DWORD tracks, DWORD sectors, DWORD bytes)
{
    *returned = 0;
    if (code == 0x80006000 && out && outSize >= 2)
    {
        *(WORD *)out = 0x0100;
        *returned = 2;
        return TRUE;
    }
    if (code == IOCTL_DISK_GET_DRIVE_GEOMETRY && out && outSize >= sizeof(DISK_GEOMETRY))
    {
        DISK_GEOMETRY *g = (DISK_GEOMETRY *)out;
        memset(g, 0, sizeof *g);
        g->Cylinders.QuadPart = cylinders;
        g->MediaType = tracks > 1 ? FixedMedia : Unknown;
        g->TracksPerCylinder = tracks;
        g->SectorsPerTrack = sectors;
        g->BytesPerSector = bytes;
        *returned = sizeof *g;
        return TRUE;
    }
    SetLastError(ERROR_INVALID_FUNCTION);
    return FALSE;
}

static BOOL sram_ioctl(DWORD code, const void *in, DWORD inSize, void *out, DWORD outSize, DWORD *returned)
{
    return amex_ioctl(code, out, outSize, returned, 0x80000 / 4, 1, 1, 4);
}

static BOOL eeprom_ioctl(DWORD code, const void *in, DWORD inSize, void *out, DWORD outSize, DWORD *returned)
{
    return amex_ioctl(code, out, outSize, returned, 1, 224, 32, 1);
}

static BOOL ds_ioctl(DWORD code, const void *in, DWORD inSize, void *out, DWORD outSize, DWORD *returned)
{
    *returned = 0;
    if (code == 0x80006004) // set up
        return TRUE;
    if (code == 0x80006010 && out && outSize >= 32) // a sector: the record
    {
        unsigned char *r = (unsigned char *)out;
        memset(r, 0, 32);
        r[8] = 4; // the region: 1 Japan, 4 export (amdaemon's "EXP")
        memcpy(r + 9, "AAVE-01A99999999", 16); // segatools' default serial number
        // Linked (LINK): cabinet k's own, its last digit k from cabinet 2 on. The shop's server box
        // knows the cabinets by it: with the same one, it answers the first only (the other ones
        // search for it forever, "Connection cannot confirm")
        static int k = -1;
        if (k < 0)
        {
            k = g_game && g_game->nu ? wl_link_number() : 0;
            if (k > 1)
                wl_log("idz: cabinet %d of LINK: its board's serial number AAVE-01A9999999%d", k, k % 10);
        }
        if (k > 1)
            r[24] = (unsigned char)('0' + k % 10);
        *(unsigned *)r = wl_crc32(r + 4, 28);
        *returned = 32;
        return TRUE;
    }
    return amex_ioctl(code, out, outSize, returned, 1, 1, 2, 32);
}

static BOOL gpio_ioctl(DWORD code, const void *in, DWORD inSize, void *out, DWORD outSize, DWORD *returned)
{
    *returned = 0;
    switch (code)
    {
    case 0x8000A004: // the LEDs
        return TRUE;
    case 0x80006008: // the push buttons: bit 0 Test, 1 Service
    case 0x8000600C: // the DIP switches
        if (!out || outSize < 4)
            break;
        *(DWORD *)out = code == 0x8000600C ? 0x01 : 0;
        *returned = 4;
        return TRUE;
    case 0x80006014: // what the board has: a byte, then 32 ports (a byte, their count, their type)
        if (!out || outSize < 129)
            break;
        {
            unsigned char *p = (unsigned char *)out;
            memset(p, 0, 129);
            static const unsigned char ports[3][2] = {{2, 1}, {8, 2}, {2, 3}}; // 2 LEDs, 8 DIP switches, 2 push buttons
            for (int i = 0; i < 3; i++)
            {
                p[1 + 4 * i + 1] = ports[i][0];
                p[1 + 4 * i + 2] = ports[i][1];
            }
            *returned = 129;
        }
        return TRUE;
    }
    SetLastError(ERROR_INVALID_FUNCTION);
    return FALSE;
}

static const WlVirtualDevice g_nuSram = {"\\\\.\\amexsram", sram_ioctl, sram_read, sram_write, NULL, NULL};
static const WlVirtualDevice g_nuEeprom = {"\\\\.\\amexeeprom", eeprom_ioctl, eeprom_read, eeprom_write, NULL, NULL};
static const WlVirtualDevice g_nuDs = {"\\\\.\\amexds", ds_ioctl, NULL, NULL, NULL, NULL};
static const WlVirtualDevice g_nuGpio = {"\\\\.\\amexgpio", gpio_ioctl, NULL, NULL, NULL, NULL};

// ------------------------------------------------------------------------------
// The VFD of the e-money reader, Futaba GP1232A02A on COM4 (segatools' board/vfd.c): text and
// pictures written to it; it answers only its version request (1B 5B): 02 "01.20" 03
// ------------------------------------------------------------------------------

static unsigned char g_vfdAnswer[16];
static int g_vfdAnswerLength;
static CRITICAL_SECTION g_vfdLock;

static BOOL vfd_write(const void *buffer, DWORD size, DWORD *written, LONGLONG offset)
{
    const unsigned char *b = (const unsigned char *)buffer;
    *written = size;
    EnterCriticalSection(&g_vfdLock);
    for (DWORD i = 0; i + 1 < size; i++)
        if (b[i] == 0x1B && b[i + 1] == 0x5B)
        {
            static const unsigned char version[] = {0x02, '0', '1', '.', '2', '0', 0x03};
            memcpy(g_vfdAnswer, version, sizeof version);
            g_vfdAnswerLength = sizeof version;
        }
    LeaveCriticalSection(&g_vfdLock);
    static int logged;
    if (logged++ < 10)
        wl_log_hex("vfd: written", buffer, size < 16 ? size : 16);
    return TRUE;
}

static BOOL vfd_read(void *buffer, DWORD size, DWORD *read, LONGLONG offset)
{
    EnterCriticalSection(&g_vfdLock);
    DWORD n = (DWORD)g_vfdAnswerLength < size ? (DWORD)g_vfdAnswerLength : size;
    memcpy(buffer, g_vfdAnswer, n);
    memmove(g_vfdAnswer, g_vfdAnswer + n, g_vfdAnswerLength - n);
    g_vfdAnswerLength -= n;
    LeaveCriticalSection(&g_vfdLock);
    *read = n;
    return TRUE;
}

static DWORD vfd_modem(void)
{
    return MS_CTS_ON | MS_DSR_ON;
}

static DWORD vfd_waiting(void)
{
    return (DWORD)g_vfdAnswerLength;
}

static WlVirtualDevice g_vfd = {"COM4", NULL, vfd_read, vfd_write, vfd_modem, vfd_waiting};

// ------------------------------------------------------------------------------
// The card reader, Sega 837-15396 "Aime" (gen 3) on COM3, Initial D Zero's 837-15286 on COM10,
// 115200 bauds (segatools' board/sg-frame.c, sg-nfc.c, sg-led.c). Frames: E0, then the length
// (the bytes up to the checksum), the address (0 the NFC reader, 8 its LEDs), a sequence number,
// the command, the payload's length (an answer: its status first), the payload, an 8-bit sum; D0
// escapes D0 and E0 (the byte minus 1 follows). Insert / P1_Card holds a virtual MIFARE Aime
// (access code Game.AIME_ACCESS_CODE; empty, the default: no card is put on the reader).
// ------------------------------------------------------------------------------

static unsigned char g_aimeIn[512], g_aimeOut[1024];
static int g_aimeInLength, g_aimeOutLength;
static CRITICAL_SECTION g_aimeLock;
static unsigned char g_aimeUid[4], g_aimeBcd[10];
static int g_aimeIdReady, g_aimeNoCode;
static char g_aimeAccess[WL_OPTION_VALUE_SIZE];

// The card stays on the reader 3 s after Insert / P1_Card is let go, as a real one held to it:
// amdaemon polls twice a second, then reads the blocks; a card gone between the poll and the
// reads gives blocks of zeros, so an all-zero access code that Aimedb does not find. The action's
// state is the game's (it has the keyboard's focus), through the shared inputs: P1_Card as bound in
// controls.ini (Insert by default). Without the game's inputs (amdaemon alone), the Insert key.
static int aime_card_held(void)
{
    static volatile LONG until; // 0: never held, else it would count as held when the PC's count is past 2^31 ms
    int card = g_table == g_inputs ? IN_CARD : g_table == g_idzInputs || g_table == g_idacInputs ? IDZ_CARD : -1;
    SharedInputs *shared = g_shared ? g_shared : shared_inputs();
    int held = card >= 0 && shared && shared->writer ? input_raw(card) != 0 : (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
    LONG now = (LONG)GetTickCount();
    if (held)
        InterlockedExchange(&until, (now + 3000) | 1);
    LONG end = until;
    if (end && end - now <= 0)
        InterlockedCompareExchange(&until, 0, end);
    return held || (end && end - now > 0);
}

static void aime_access_apply(const char *value)
{
    snprintf(g_aimeAccess, sizeof g_aimeAccess, "%s", value ? value : "");
    g_aimeIdReady = 0;
}

static void aime_card_id(void)
{
    if (g_aimeIdReady)
        return;
    char code[64];
    if (g_aimeAccess[0])
        snprintf(code, sizeof code, "%s", g_aimeAccess);
    else
        wl_game_option("AIME_ACCESS_CODE", code, sizeof code);
    char digits[21];
    int n = 0;
    for (const char *p = code; *p && n < 20; p++)
        if (*p >= '0' && *p <= '9')
            digits[n++] = *p;
    g_aimeNoCode = n == 0;
    if (g_aimeNoCode)
        wl_log("aime: no card number set (AIME_ACCESS_CODE empty): Insert / P1_Card puts no card on the reader");
    while (n < 20)
        digits[n++] = '0';
    digits[20] = 0;
    for (int i = 0; i < 10; i++)
        g_aimeBcd[i] = (unsigned char)((digits[i * 2] - '0') << 4 | (digits[i * 2 + 1] - '0'));
    g_aimeUid[0] = 0x01;
    g_aimeUid[1] = g_aimeBcd[7];
    g_aimeUid[2] = g_aimeBcd[8];
    g_aimeUid[3] = g_aimeBcd[9];
    if (g_aimeUid[0] == 0x88)
        g_aimeUid[0] = 0x01;
    g_aimeIdReady = 1;
    wl_log("aime: virtual card access_code=%.20s (Insert / P1_Card)", digits);
}

static void aime_put(unsigned char b)
{
    if (g_aimeOutLength + 2 > (int)sizeof g_aimeOut)
        return;
    if (b == 0xE0 || b == 0xD0)
    {
        g_aimeOut[g_aimeOutLength++] = 0xD0;
        b--;
    }
    g_aimeOut[g_aimeOutLength++] = b;
}

static void aime_answer(const unsigned char *req, int status, const void *payload, int n)
{
    unsigned char h[6] = {(unsigned char)(6 + n), req[1], req[2], req[3], (unsigned char)status, (unsigned char)n};
    unsigned char sum = 0;
    if (g_aimeOutLength < (int)sizeof g_aimeOut)
        g_aimeOut[g_aimeOutLength++] = 0xE0;
    for (int i = 0; i < 6; i++)
    {
        sum += h[i];
        aime_put(h[i]);
    }
    for (int i = 0; i < n; i++)
    {
        sum += ((const unsigned char *)payload)[i];
        aime_put(((const unsigned char *)payload)[i]);
    }
    aime_put(sum);
}

// The firmware version amdaemon expects: the newest of its firmware files in the game's folder
// (update_<board>_<sum>_<version>.bin; Initial D Zero Ver.2 has both _92 and _93, and amdaemon takes 93:
// answered 92, it puts the reader in its update mode and the game stays on "Aime Firm Updating"),
// else the game's own value
static unsigned char aime_firmware(void)
{
    static int found = -1;
    if (found >= 0)
        return (unsigned char)found;
    found = g_game->aimeFirmware;
    if (IS_IDAC)
    {
        found = g_idacGen3 ? 0x94 : 0x92;
        wl_log("aime: reader firmware version %02x (THE ARCADE, %s)", found, g_idacGen3 ? "837-15396" : "837-15286");
        return (unsigned char)found;
    }
    wchar_t pattern[MAX_PATH];
    swprintf(pattern, MAX_PATH, L"%s\\update_*.bin", g_root);
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW(pattern, &f);
    if (h != INVALID_HANDLE_VALUE)
    {
        int best = -1;
        do
        {
            const wchar_t *dot = wcsrchr(f.cFileName, L'.'), *us = wcsrchr(f.cFileName, L'_');
            if (dot && us && dot - us == 3)
            {
                int v = (int)wcstol(us + 1, NULL, 16);
                if (v > best)
                    best = v;
            }
        } while (FindNextFileW(h, &f));
        FindClose(h);
        if (best > 0 && best < 256)
            found = best;
    }
    wl_log("aime: reader firmware version %02x", found);
    return (unsigned char)found;
}

// The real reader's card, when CARD_READER chose one; a FeliCa answered as an Amusement IC card: its
// PMm (segatools' iccard/felica.c, public domain), system code 88B4
static WlNfcCard g_aimeReal;
static const unsigned char g_aicPmm[8] = {0x00, 0xF1, 0x00, 0x00, 0x00, 0x01, 0x43, 0x00};

// 71: the card's IDm (8 bytes), then a FeliCa frame (its length, the command, ...); the answer the
// same way, the command + 1, the IDm after it but for a poll. As segatools' felica.c answers: poll
// (00) the IDm and PMm (and the system code asked for), the system codes (0C), a read (06: block 82
// the IDm and 00 78 00..., the others zeros), a write (08) and the AIC's A4 accepted
static void aime_felica(const unsigned char *r, int n, int felica)
{
    const unsigned char *p = r + 5, *f = p + 8;
    if (!felica || n < 10 || f[0] < 2 || 8 + f[0] > n || memcmp(p, g_aimeReal.idm, 8))
    {
        aime_answer(r, 1, NULL, 0);
        return;
    }
    int code = f[1], len = f[0];
    unsigned char a[250];
    int k = 1;
    a[k++] = (unsigned char)(code + 1);
    if (code != 0x00)
    {
        if (len < 10 || memcmp(f + 2, g_aimeReal.idm, 8))
        {
            aime_answer(r, 1, NULL, 0);
            return;
        }
        memcpy(a + k, g_aimeReal.idm, 8);
        k += 8;
    }
    switch (code)
    {
    case 0x00: // poll: system code, request code, time slot
        memcpy(a + k, g_aimeReal.idm, 8);
        memcpy(a + k + 8, g_aicPmm, 8);
        k += 16;
        if (len >= 5 && f[4] == 0x01)
        {
            a[k++] = 0x88;
            a[k++] = 0xB4;
        }
        break;
    case 0x0C: // the system codes
        a[k++] = 1;
        a[k++] = 0x88;
        a[k++] = 0xB4;
        break;
    case 0x06: // read without encryption: services (count, codes), blocks (count, 2 bytes each)
    {
        int at = 10, services = at < len ? f[at] : 0;
        at += 1 + services * 2;
        int blocks = at < len ? f[at] : 0;
        at++;
        a[k++] = 0, a[k++] = 0; // status
        a[k++] = (unsigned char)blocks;
        for (int i = 0; i < blocks && k + 16 <= (int)sizeof a; i++, at += 2)
        {
            int b = at + 1 < len ? f[at + 1] : 0;
            memset(a + k, 0, 16);
            if (b == 0x82)
            {
                memcpy(a + k, g_aimeReal.idm, 8);
                a[k + 9] = 0x78;
            }
            k += 16;
        }
        break;
    }
    case 0x08: // write without encryption
        a[k++] = 0, a[k++] = 0;
        break;
    default: // A4, the AIC's own
        a[k++] = 0;
        break;
    }
    a[0] = (unsigned char)k;
    aime_answer(r, 0, a, k);
}

// One request (unescaped, its checksum checked): length, address, sequence, command, payload
// length, payload
static void aime_request(const unsigned char *r, int length)
{
    int addr = r[1], cmd = r[3], n = length > 4 ? r[4] : 0;
    static unsigned logged[256];
    if (logged[cmd]++ < 3)
        wl_log("aime: %s command %02x (%d bytes)", addr == 8 ? "LEDs" : "reader", cmd, n);
    if (addr == 8) // the LEDs
    {
        static const char info[] = "000-00000\xFF\x11\x40";
        static const unsigned char zero = 0;
        if (cmd == 0xF0) // board info
            aime_answer(r, 0, info, 12);
        else if (cmd == 0xF5) // reset
            aime_answer(r, 0, &zero, 1);
        else if (cmd == 0x81) // a colour gets no answer; a real reader's LEDs take it
        {
            if (n >= 3 && length >= 8)
                wl_nfc_led(r[5], r[6], r[7]);
        }
        else
            aime_answer(r, 0, NULL, 0);
        return;
    }
    static const unsigned char none = 0;
    unsigned char block[16] = {0};
    // The card: the emulated one (Insert / P1_Card), or the one on the PC's real reader (CARD_READER,
    // nfcreader.h): a MIFARE Aime or Banapass as the emulated one, its UID and its access code; a
    // FeliCa as an Amusement IC card (its IDm, the AIC PMm), answered through 71 below
    int present, felica = 0;
    if (wl_nfc_mode() != WL_NFC_EMULATED)
    {
        present = wl_nfc_card(&g_aimeReal);
        felica = present && g_aimeReal.type == WL_NFC_FELICA;
        if (present && !felica)
        {
            memcpy(g_aimeUid, g_aimeReal.uid + (g_aimeReal.uidLength >= 7 ? 3 : 0), 4);
            memcpy(g_aimeBcd, g_aimeReal.access, 10);
        }
    }
    else
    {
        aime_card_id();
        present = !g_aimeNoCode && aime_card_held();
    }
    switch (cmd)
    {
    case 0x62: // reset
        aime_answer(r, 3, NULL, 0);
        break;
    case 0x30: // firmware version, as amdaemon's firmware file (SWDC's update_15396_6728_94.bin, Initial D
               // Zero's update_15286exp_6731_92.bin)
    {
        unsigned char firmware = aime_firmware();
        aime_answer(r, 0, &firmware, 1);
    }
        break;
    case 0x32: // hardware version
    {
        const char *hardware = IS_IDAC && g_idacGen3 ? "837-15396" : g_game->aimeHardware;
        aime_answer(r, 0, hardware, (int)strlen(hardware));
    }
        break;
    case 0x42: // poll: MIFARE when Insert / P1_Card is held (or a real card is on the reader)
        if (felica)
        {
            unsigned char poll[19] = {1, 0x20, 0x10};
            memcpy(poll + 3, g_aimeReal.idm, 8);
            memcpy(poll + 11, g_aicPmm, 8);
            aime_answer(r, 0, poll, 19);
        }
        else if (present)
        {
            unsigned char poll[7] = {1, 0x10, 4, g_aimeUid[0], g_aimeUid[1], g_aimeUid[2], g_aimeUid[3]};
            aime_answer(r, 0, poll, 7);
        }
        else
            aime_answer(r, 0, &none, 1);
        break;
    case 0x52: // a card's block (UID + block number in the request)
    {
        int blockNo = n >= 5 ? r[9] : 0;
        if (present && !felica)
        {
            if (wl_nfc_mode() != WL_NFC_EMULATED && g_aimeReal.blocksRead && blockNo < 3) // the real card's own blocks
                memcpy(block, g_aimeReal.blocks[blockNo], 16);
            else if (blockNo == 0)
            {
                memcpy(block, g_aimeUid, 4);
                block[4] = (unsigned char)(g_aimeUid[0] ^ g_aimeUid[1] ^ g_aimeUid[2] ^ g_aimeUid[3]);
                block[5] = 0x08;
                block[6] = 0x04;
            }
            else if (blockNo == 2) // an Aime's access code: bytes 6 to 15 of block 2, where
                                   // amdaemon reads it
                memcpy(block + 6, g_aimeBcd, 10);
        }
        aime_answer(r, 0, block, 16);
        break;
    }
    case 0x61: // hex data
        aime_answer(r, n == 0x2B ? 0x20 : 0, NULL, 0);
        break;
    case 0x71: // a FeliCa command passed to the card
        aime_felica(r, n, felica);
        break;
    default: // 40/41 radio on/off, 43 select, 50/51/54/55 keys, 60 update mode...
        aime_answer(r, 0, NULL, 0);
        break;
    }
}

static BOOL aime_write(const void *buffer, DWORD size, DWORD *written, LONGLONG offset)
{
    const unsigned char *b = (const unsigned char *)buffer;
    *written = size;
    EnterCriticalSection(&g_aimeLock);
    static int escaped;
    for (DWORD i = 0; i < size; i++)
    {
        unsigned char c = b[i];
        if (c == 0xE0) // a frame starts
        {
            g_aimeInLength = 0;
            escaped = 0;
            continue;
        }
        if (c == 0xD0)
        {
            escaped = 1;
            continue;
        }
        if (escaped)
        {
            c++;
            escaped = 0;
        }
        if (g_aimeInLength < (int)sizeof g_aimeIn)
            g_aimeIn[g_aimeInLength++] = c;
        // Complete: the length's bytes then the checksum
        if (g_aimeInLength >= 2 && g_aimeInLength == g_aimeIn[0] + 1)
        {
            unsigned char sum = 0;
            for (int k = 0; k < g_aimeInLength - 1; k++)
                sum += g_aimeIn[k];
            if (sum == g_aimeIn[g_aimeInLength - 1] && g_aimeInLength >= 5)
                aime_request(g_aimeIn, g_aimeInLength - 1);
            g_aimeInLength = 0;
        }
    }
    LeaveCriticalSection(&g_aimeLock);
    return TRUE;
}

static BOOL aime_read(void *buffer, DWORD size, DWORD *read, LONGLONG offset)
{
    EnterCriticalSection(&g_aimeLock);
    DWORD n = (DWORD)g_aimeOutLength < size ? (DWORD)g_aimeOutLength : size;
    memcpy(buffer, g_aimeOut, n);
    memmove(g_aimeOut, g_aimeOut + n, g_aimeOutLength - n);
    g_aimeOutLength -= n;
    LeaveCriticalSection(&g_aimeLock);
    *read = n;
    return TRUE;
}

static DWORD aime_waiting(void)
{
    return (DWORD)g_aimeOutLength;
}

static WlVirtualDevice g_aime = {"COM3", NULL, aime_read, aime_write, vfd_modem, aime_waiting};

// ------------------------------------------------------------------------------
// The game's LED board, Sega 837-15070 on COM2 (segatools' board/led15070.c, led15070-frame.c):
// frames E0, destination, source (the host 01, the board 00 for SWDC), the length, the data, an 8-bit sum
// (after E0); the same escaping as the reader's. An answer: status 01, the command, report 01,
// its data. After a reset (10) every command is answered. Used in Cabinet mode only.
// ------------------------------------------------------------------------------

static unsigned char g_ledIn[300], g_ledOut[512];
static int g_ledInLength, g_ledOutLength, g_ledAcks;
static unsigned char g_ledHost = 0x01, g_ledBoard = 0x11; // the last request's source and destination
static CRITICAL_SECTION g_ledLock;

static void led_answer(int cmd, const unsigned char *data, int n)
{
    unsigned char f[48] = {g_ledHost, g_ledBoard, (unsigned char)(3 + n), 0x01, (unsigned char)cmd, 0x01};
    if (n < 0 || n > (int)sizeof f - 6 || (n && !data))
        return;
    // its start byte, each byte escaped at worst, its sum escaped at worst: not written unless it fits
    if (g_ledOutLength + 1 + 2 * (6 + n) + 2 > (int)sizeof g_ledOut)
        return;
    if (n)
        memcpy(f + 6, data, n);
    unsigned char sum = 0;
    g_ledOut[g_ledOutLength++] = 0xE0;
    for (int i = 0; i < 6 + n; i++)
    {
        sum += f[i];
        unsigned char b = f[i];
        if (b == 0xE0 || b == 0xD0)
        {
            g_ledOut[g_ledOutLength++] = 0xD0;
            b--;
        }
        g_ledOut[g_ledOutLength++] = b;
    }
    if (sum == 0xE0 || sum == 0xD0)
    {
        g_ledOut[g_ledOutLength++] = 0xD0;
        sum--;
    }
    g_ledOut[g_ledOutLength++] = sum;
}

// The lamps, sent to the network outputs as each update (3C) shows them: led0_r to led8_b, the 9 RGB
// LEDs SWDC lights (0-255), and fet0 to fet2 its 3 power outputs (39). The colours: 31 one LED
// (index, R, G, B), 32 flashing and 33 fading ones (first, count, step, R, G, B, speed), the
// flashing and the fading not played: their colour shown as it is set. Its OUTPUT TEST: LEFT UP
// LED 0, LEFT CENTER 1 to 3, LEFT DOWN 4 to 6, RIGHT UP 7 and 8; RIGHT CENTER, RIGHT DOWN and the two
// SEAT LEDs light none of these: each LED lit past the ninth is logged once, to find them
#define LED_BOARD_LEDS 32
#define LED_SWDC_LEDS 9
static unsigned char g_ledColour[LED_BOARD_LEDS][3], g_ledFet[3];
static int g_ledValue = -1; // led0_r's number in the network outputs, -1 when not declared

static void led_declare(void)
{
    static const char *const colour[3] = {"r", "g", "b"}, *const label[3] = {WL_N("rouge"), WL_N("vert"), WL_N("bleu")};
    for (int led = 0; led < LED_SWDC_LEDS; led++)
        for (int c = 0; c < 3; c++)
        {
            char name[32], about[128];
            snprintf(name, sizeof name, "led%d_%s", led, colour[c]);
            snprintf(about, sizeof about, wl_tr("Carte LED 837-15070 : LED %d, %s, 0 éteinte à 255"), led + 1, wl_tr(label[c]));
            int i = wl_outputs_declare_value(name, wl_tr("intensité (0-255)"), about);
            if (!led && !c)
                g_ledValue = i;
        }
    for (int f = 0; f < 3; f++)
    {
        char name[32], about[128];
        snprintf(name, sizeof name, "fet%d", f);
        snprintf(about, sizeof about, wl_tr("Carte LED 837-15070 : sortie de puissance %d (commande 39), 0 à 255"), f + 1);
        wl_outputs_declare_value(name, wl_tr("intensité (0-255)"), about);
    }
}

static void led_lamps(int cmd, const unsigned char *p, int n)
{
    static unsigned logged;
    static int outside;
    if (cmd >= 0x31 && cmd <= 0x33 && n >= 1 && p[0] >= LED_BOARD_LEDS && !outside++)
        wl_log("led: command %02x for LED %d, past the %d kept", cmd, p[0], LED_BOARD_LEDS);
    if (cmd == 0x31 && n >= 4 && p[0] < LED_BOARD_LEDS)
        memcpy(g_ledColour[p[0]], p + 1, 3);
    else if ((cmd == 0x32 || cmd == 0x33) && n >= 6)
    {
        int step = p[2] ? p[2] : 1;
        for (int i = p[0]; i < p[0] + p[1] && i < LED_BOARD_LEDS; i += step)
            memcpy(g_ledColour[i], p + 3, 3);
    }
    else if (cmd == 0x39 && n >= 3)
        memcpy(g_ledFet, p, 3);
    for (int i = LED_SWDC_LEDS; i < LED_BOARD_LEDS; i++)
        if (!(logged >> i & 1) && (g_ledColour[i][0] || g_ledColour[i][1] || g_ledColour[i][2]))
        {
            logged |= 1u << i;
            wl_log("led: LED %d lit (%d, %d, %d), not sent", i, g_ledColour[i][0], g_ledColour[i][1], g_ledColour[i][2]);
        }
    if (cmd == 0x3C && g_ledValue >= 0)
    {
        for (int i = 0; i < LED_SWDC_LEDS * 3; i++)
            wl_outputs_value(g_ledValue + i, g_ledColour[i / 3][i % 3]);
        for (int f = 0; f < 3; f++)
            wl_outputs_value(g_ledValue + LED_SWDC_LEDS * 3 + f, g_ledFet[f]);
    }
}

// destination, source, length, command, payload
static void led_request(const unsigned char *r, int length)
{
    int cmd = r[3];
    g_ledBoard = r[0]; // SWDC's board answers as 00
    g_ledHost = r[1];
    static unsigned logged[256];
    if (logged[cmd]++ < 3)
        wl_log("led: command %02x (%d bytes)", cmd, r[2]);
    led_lamps(cmd, r + 4, length - 4);
    static const unsigned char info[10] = {'1', '5', '0', '7', '0', '-', '0', '4', 0xFF, 0x90}; // board 15070-04, firmware 90
    static const unsigned char status[4] = {0}, sum[2] = {0xAD, 0xF7}, protocol[3] = {1, 1, 4};
    switch (cmd)
    {
    case 0x10: // reset: the commands answered from now on
        g_ledAcks = 1;
        led_answer(cmd, NULL, 0);
        break;
    case 0xF0:
        led_answer(cmd, info, 10);
        break;
    case 0xF1:
        led_answer(cmd, status, 4);
        break;
    case 0xF2:
        led_answer(cmd, sum, 2);
        break;
    case 0xF3:
        led_answer(cmd, protocol, 3);
        break;
    case 0x7C: // EEPROM read: 0
    {
        static const unsigned char zero = 0;
        led_answer(cmd, &zero, 1);
        break;
    }
    case 0x7D:
        g_ledAcks = 1;
        led_answer(cmd, NULL, 0);
        break;
    case 0x7E:
        g_ledAcks = 0;
        break;
    default:
        if (g_ledAcks)
            led_answer(cmd, length > 5 && cmd == 0x7B ? r + 4 : NULL, cmd == 0x7B ? 2 : 0);
        break;
    }
}

static BOOL led_write(const void *buffer, DWORD size, DWORD *written, LONGLONG offset)
{
    const unsigned char *b = (const unsigned char *)buffer;
    *written = size;
    EnterCriticalSection(&g_ledLock);
    static int escaped;
    for (DWORD i = 0; i < size; i++)
    {
        unsigned char c = b[i];
        if (c == 0xE0)
        {
            g_ledInLength = 0;
            escaped = 0;
            continue;
        }
        if (c == 0xD0)
        {
            escaped = 1;
            continue;
        }
        if (escaped)
        {
            c++;
            escaped = 0;
        }
        if (g_ledInLength < (int)sizeof g_ledIn)
            g_ledIn[g_ledInLength++] = c;
        // destination, source, length, the length's bytes, the sum
        if (g_ledInLength >= 4 && g_ledInLength == g_ledIn[2] + 4)
        {
            unsigned char sum = 0;
            for (int k = 0; k < g_ledInLength - 1; k++)
                sum += g_ledIn[k];
            if (sum == g_ledIn[g_ledInLength - 1])
                led_request(g_ledIn, g_ledInLength - 1);
            g_ledInLength = 0;
        }
    }
    LeaveCriticalSection(&g_ledLock);
    return TRUE;
}

static BOOL led_read(void *buffer, DWORD size, DWORD *read, LONGLONG offset)
{
    EnterCriticalSection(&g_ledLock);
    DWORD n = (DWORD)g_ledOutLength < size ? (DWORD)g_ledOutLength : size;
    memcpy(buffer, g_ledOut, n);
    memmove(g_ledOut, g_ledOut + n, g_ledOutLength - n);
    g_ledOutLength -= n;
    LeaveCriticalSection(&g_ledLock);
    *read = n;
    return TRUE;
}

static DWORD led_waiting(void)
{
    return (DWORD)g_ledOutLength;
}

static WlVirtualDevice g_led = {"COM2", NULL, led_read, led_write, vfd_modem, led_waiting};

// ------------------------------------------------------------------------------
// The dashboard, Sega 838-15415 "Indicator BD" on a USB serial port (COM20 to COM29, the first
// found in Windows' list), used in Cabinet mode only: a text line ended by \r\n, its fields
// separated by ':' (BP_DashBoard), "pr" alone about every 17 ms, the values with it about every
// 35 ms in a race: "sp1*0*2*" the speed (three digits, each followed by '*'; '*' for a blank
// digit), "gr2" the gear, "le11110000" 8 lamps (a bar filled from the left with the revs, it
// seems), "rp******" the revs (blank in a race). Each line is answered "ps" and the wheel's six
// buttons, '0' or '1' (yellow, red, green, blue, right paddle, left paddle: the input test's).
// The values go to the network outputs: speed, gear, rpm, dash_lamp0 to dash_lamp7
// ------------------------------------------------------------------------------

static char g_dashLine[256], g_dashOut[256];
static int g_dashLineLength, g_dashOutLength;
static CRITICAL_SECTION g_dashLock;
static int g_dashValue = -1; // speed's number in the network outputs, then gear, rpm and the lamps

#define DASH_LAMPS 8

static void dash_declare(void)
{
    g_dashValue = wl_outputs_declare_value("speed", wl_tr("nombre (0-999)"), wl_tr("Tableau de bord (mode Cabinet) : la vitesse affichée, km/h"));
    wl_outputs_declare_value("gear", wl_tr("nombre"), wl_tr("Tableau de bord (mode Cabinet) : le rapport affiché"));
    wl_outputs_declare_value("rpm", wl_tr("nombre"), wl_tr("Tableau de bord (mode Cabinet) : le régime affiché (vide en course : 0)"));
    for (int i = 0; i < DASH_LAMPS; i++)
    {
        char name[32], about[128];
        snprintf(name, sizeof name, "dash_lamp%d", i);
        snprintf(about, sizeof about,
                 wl_tr("Tableau de bord (mode Cabinet) : lampe %d de la barre (allumée de gauche à droite avec le régime, semble-t-il)"), i + 1);
        wl_outputs_declare_value(name, "bit (0/1)", about);
    }
}

// A field's digits, the blanks ('*') left out: "1*0*2*" 102, "**9*7*" 97, "******" 0
static int dash_number(const char *p, int n)
{
    int v = 0;
    for (int i = 0; i < n && p[i] && p[i] != ':' && p[i] != '\r'; i++)
        if (p[i] >= '0' && p[i] <= '9')
            v = v * 10 + p[i] - '0';
    return v;
}

static void dash_line(const char *line, int length)
{
    if (g_dashValue < 0)
        return;
    for (const char *p = line; p < line + length;)
    {
        const char *end = (const char *)memchr(p, ':', line + length - p);
        int n = (int)((end ? end : line + length) - p);
        if (n > 2 && !memcmp(p, "sp", 2))
            wl_outputs_value(g_dashValue, dash_number(p + 2, n - 2));
        else if (n > 2 && !memcmp(p, "gr", 2))
            wl_outputs_value(g_dashValue + 1, dash_number(p + 2, n - 2));
        else if (n > 2 && !memcmp(p, "rp", 2))
            wl_outputs_value(g_dashValue + 2, dash_number(p + 2, n - 2));
        else if (n > 2 && !memcmp(p, "le", 2))
            for (int i = 0; i < DASH_LAMPS && i < n - 2; i++)
                wl_outputs_value(g_dashValue + 3 + i, p[2 + i] == '1');
        if (!end)
            break;
        p = end + 1;
    }
}

static BOOL dash_write(const void *buffer, DWORD size, DWORD *written, LONGLONG offset)
{
    const char *b = (const char *)buffer;
    *written = size;
    EnterCriticalSection(&g_dashLock);
    static int logged;
    if (logged++ < 5)
        wl_log("dashboard: \"%.*s\"", (int)size, b);
    for (DWORD i = 0; i < size; i++)
    {
        if (g_dashLineLength < (int)sizeof g_dashLine - 1)
            g_dashLine[g_dashLineLength++] = b[i];
        if (b[i] != '\n')
            continue;
        dash_line(g_dashLine, g_dashLineLength - 2 > 0 ? g_dashLineLength - 2 : 0);
        g_dashLineLength = 0;
        static const int buttons[6] = {IN_YELLOW, IN_RED, IN_GREEN, IN_BLUE, IN_PADDLE_RIGHT, IN_PADDLE_LEFT};
        char status[11] = "ps";
        for (int k = 0; k < 6; k++)
            status[2 + k] = input_raw(buttons[k]) ? '1' : '0';
        memcpy(status + 8, "\r\n", 3);
        if (g_dashOutLength + 10 <= (int)sizeof g_dashOut)
        {
            memcpy(g_dashOut + g_dashOutLength, status, 10);
            g_dashOutLength += 10;
        }
    }
    LeaveCriticalSection(&g_dashLock);
    return TRUE;
}

static BOOL dash_read(void *buffer, DWORD size, DWORD *read, LONGLONG offset)
{
    EnterCriticalSection(&g_dashLock);
    DWORD n = (DWORD)g_dashOutLength < size ? (DWORD)g_dashOutLength : size;
    memcpy(buffer, g_dashOut, n);
    memmove(g_dashOut, g_dashOut + n, g_dashOutLength - n);
    g_dashOutLength -= n;
    LeaveCriticalSection(&g_dashLock);
    *read = n;
    return TRUE;
}

static DWORD dash_waiting(void)
{
    return (DWORD)g_dashOutLength;
}

static WlVirtualDevice g_dash = {"COM20", NULL, dash_read, dash_write, vfd_modem, dash_waiting};

// ------------------------------------------------------------------------------

// The board's serial number is the PC's name (segatools' platform/pcbid.c): 15 characters
#define BOARD_SERIAL "ACAE01A99999999" // made up

static BOOL(WINAPI *oGetComputerNameA)(LPSTR, LPDWORD);
static BOOL WINAPI hGetComputerNameA(LPSTR name, LPDWORD size)
{
    if (!name || !size)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DWORD n = (DWORD)strlen(BOARD_SERIAL);
    if (*size <= n)
    {
        *size = n + 1;
        SetLastError(ERROR_BUFFER_OVERFLOW);
        return FALSE;
    }
    memcpy(name, BOARD_SERIAL, n + 1);
    *size = n;
    return TRUE;
}

static WlHook g_daemonHooks[] = {
    WL_HOOK(L"kernel32.dll", GetComputerNameA),
};

// The PC's CD/DVD drives and removable disks hidden from amdaemon and the game: amdaemon looks
// for them among the volumes (FindFirstVolumeW, QueryDosDeviceW's \Device\CdRom, GetDriveTypeW)
// and stops on "Error 0919 DVD Drive Remain Error" (0917 for a USB flash drive), a drive left in
// the cabinet after an install. D:, E: and Y: are the copy's folders (drive()): fixed disks,
// whatever the PC has under these letters (a cabinet PC's DVD drive may be its E:)
static int copy_letter(wchar_t c)
{
    c = (wchar_t)towupper(c);
    return c == L'D' || c == L'E' || c == L'Y';
}

static UINT(WINAPI *oGetDriveTypeW)(LPCWSTR);

static int hidden_drive(LPCWSTR root)
{
    UINT type = oGetDriveTypeW ? oGetDriveTypeW(root) : GetDriveTypeW(root);
    if (type != DRIVE_CDROM && type != DRIVE_REMOVABLE)
        return 0;
    static volatile LONG logged;
    if (InterlockedIncrement(&logged) <= 8)
        wl_log("alls: %ls hidden (%s)", root ? root : L"(current drive)", type == DRIVE_CDROM ? "CD/DVD drive" : "removable disk");
    return 1;
}

static UINT WINAPI hGetDriveTypeW(LPCWSTR root)
{
    if (root && root[0] && root[1] == L':' && copy_letter(root[0]))
        return DRIVE_FIXED;
    return hidden_drive(root) ? DRIVE_NO_ROOT_DIR : oGetDriveTypeW(root);
}

static UINT(WINAPI *oGetDriveTypeA)(LPCSTR);
static UINT WINAPI hGetDriveTypeA(LPCSTR root)
{
    wchar_t w[MAX_PATH];
    if (!root || !MultiByteToWideChar(CP_ACP, 0, root, -1, w, MAX_PATH))
        return hGetDriveTypeW(NULL);
    return hGetDriveTypeW(w);
}

static BOOL(WINAPI *oFindNextVolumeW)(HANDLE, LPWSTR, DWORD);
static BOOL WINAPI hFindNextVolumeW(HANDLE find, LPWSTR name, DWORD length)
{
    BOOL ok;
    while ((ok = oFindNextVolumeW(find, name, length)) && hidden_drive(name))
        ;
    return ok;
}

static HANDLE(WINAPI *oFindFirstVolumeW)(LPWSTR, DWORD);
static HANDLE WINAPI hFindFirstVolumeW(LPWSTR name, DWORD length)
{
    HANDLE find = oFindFirstVolumeW(name, length);
    if (find != INVALID_HANDLE_VALUE && hidden_drive(name) && !hFindNextVolumeW(find, name, length))
    {
        DWORD error = GetLastError();
        FindVolumeClose(find);
        SetLastError(error);
        return INVALID_HANDLE_VALUE;
    }
    return find;
}

static DWORD(WINAPI *oQueryDosDeviceW)(LPCWSTR, LPWSTR, DWORD);
static DWORD WINAPI hQueryDosDeviceW(LPCWSTR name, LPWSTR target, DWORD max)
{
    DWORD n = oQueryDosDeviceW(name, target, max);
    if (name && n && target && !_wcsnicmp(target, L"\\Device\\CdRom", 13))
    {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return 0;
    }
    return n;
}

static WlHook g_driveHooks[] = {
    WL_HOOK(L"kernel32.dll", GetDriveTypeW),
    WL_HOOK(L"kernel32.dll", GetDriveTypeA),
    WL_HOOK(L"kernel32.dll", FindFirstVolumeW),
    WL_HOOK(L"kernel32.dll", FindNextVolumeW),
    WL_HOOK(L"kernel32.dll", QueryDosDeviceW),
};

// ------------------------------------------------------------------------------

// The copy's folder: the first one up from the program's holding game.bat
static int find_root(const wchar_t *exePath)
{
    wcsncpy_s(g_root, MAX_PATH, exePath, _TRUNCATE);
    for (int up = 0; up < 8; up++)
    {
        wchar_t *slash = wcsrchr(g_root, L'\\');
        if (!slash)
            return 0;
        *slash = 0;
        wchar_t bat[MAX_PATH];
        swprintf(bat, MAX_PATH, L"%s\\game.bat", g_root);
        if (GetFileAttributesW(bat) != INVALID_FILE_ATTRIBUTES)
            return 1;
    }
    return 0;
}

// Sega Nu's: the program's folder, when the game is there (amdaemon beside it)
static int nu_root(const wchar_t *exePath)
{
    wcsncpy_s(g_root, MAX_PATH, exePath, _TRUNCATE);
    wchar_t *slash = wcsrchr(g_root, L'\\');
    if (!slash)
        return 0;
    *slash = 0;
    wchar_t game[MAX_PATH];
    swprintf(game, MAX_PATH, L"%s\\%s", g_root, g_games[1].exe);
    return GetFileAttributesW(game) != INVALID_FILE_ATTRIBUTES;
}

// The drives' folders, made once the write folder is known (swdc_folders)
static wchar_t g_driveFolders[3][MAX_PATH];
static int g_driveCount;

static void drive(const char *letter, const wchar_t *folder)
{
    wchar_t rel[MAX_PATH], path[MAX_PATH];
    swprintf(rel, MAX_PATH, L"%s\\%s", g_root, folder);
    DWORD n = GetFullPathNameW(rel, MAX_PATH, path, NULL); // a folder above the copy's: ..\ resolved
    if (!n || n >= MAX_PATH)
        wcscpy_s(path, MAX_PATH, rel);
    if (g_driveCount < 3)
        wcscpy_s(g_driveFolders[g_driveCount++], MAX_PATH, path);
    char to[MAX_PATH];
    WideCharToMultiByte(CP_ACP, 0, path, -1, to, sizeof to, NULL, NULL);
    wl_files_redirect(letter, to);
}

// Whether the copy's folder has the AMFS's first file
static int has_icf(const wchar_t *folder)
{
    wchar_t path[MAX_PATH];
    swprintf(path, MAX_PATH, L"%s\\%s\\ICF1", g_root, folder);
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

// amdaemon's settings for a cabinet alone, beside the game's config.json: the services that need
// Sega's network or other cabinets off (ALL.Net's accounting, the network delivery, the electronic
// money, the LAN install), and the language of its own messages (errors, warnings:
// am_resources). The launcher gives amdaemon this file (-c); written here, in amdaemon, before it
// reads its settings. The game's own texts are Japanese whatever the language. The language by
// its English name, that of amdaemon's resources (am_resources\error.<language>.dll)
static void amdaemon_settings(void)
{
    char language[32];
    wl_game_option("LANGUAGE", language, sizeof language);
    const char *name = "english";
    if (!_stricmp(language, "JAPANESE"))
        name = "japanese";
    else if (!_stricmp(language, "CHINESE"))
        name = "chinese";
    wchar_t path[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, path);
    if (!n || n + 32 > MAX_PATH)
        return;
    swprintf(path + n, MAX_PATH - n, L"windowsloader-%S-amdaemon.json", g_game->name);
    // Initial D THE ARCADE: its card set by DHCP, as segatools' config_hook.json has it, for a
    // cabinet's copy without that file (amdaemon runs in AMDaemon, the launcher leaves the file out):
    // else amdaemon sets the seat's fixed address with netsh (refused here), "Error 0032 Main board
    // Malfunctioning". A copy with its own config_hook.json keeps its network settings
    int dhcp = IS_IDAC && GetFileAttributesW(L"config_hook.json") == INVALID_FILE_ATTRIBUTES;
    if (dhcp)
        wl_log("alls: no config_hook.json in the copy (left out of amdaemon's settings): its card set by DHCP");
    char json[768];
    int len = snprintf(json, sizeof json,
                       "{\r\n"
                       "    \"common\" : { \"max_player\" : 1, \"language\" : \"%s\", \"custom_resource_id\" : [\"common\"] },\r\n"
                       "    \"allnet_accounting\" : { \"enable\" : false },\r\n"
                       "    \"net_delivery\" : { \"enable\" : false },\r\n"
                       "    \"emoney\" : { \"enable\" : false },\r\n"
                       "    \"abaas_log\" : { \"enable\" : true, \"root_path\" : \"log\" },\r\n"
                       "    \"lan_install\" : { \"enable\" : false }%s\r\n"
                       "}\r\n",
                       name, dhcp ? ",\r\n    \"network\" : { \"property\" : { \"dhcp\" : true } }" : "");
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD written = 0;
    if (f == INVALID_HANDLE_VALUE || !WriteFile(f, json, (DWORD)len, &written, NULL) || (int)written != len)
        wl_log("alls: amdaemon's settings could not be written to the temporary folder");
    else
        wl_log("alls: amdaemon's settings for a cabinet alone (language: %s)", name);
    if (f != INVALID_HANDLE_VALUE)
        CloseHandle(f);
}

// A race's start, as Initial D Zero's traces say ("Create seqRace %s", "Create seqStoryRace", "Create
// seqVSRace"...; not seqRaceTest): counted in the shared memory for amdaemon's shifter (idz_shifter)
static void idz_race_trace(const char *text)
{
    if (strncmp(text, "Create seq", 10))
        return;
    const char *name = text + 10, *end = name;
    while ((*end >= 'A' && *end <= 'Z') || (*end >= 'a' && *end <= 'z'))
        end++;
    if (end - name < 4 || strncmp(end - 4, "Race", 4))
        return;
    SharedInputs *s = shared_inputs();
    if (s)
        InterlockedIncrement(&s->races);
    wl_log("idz: %s: a race begins, the kept gear back to 1st", text);
}

// Initial D Zero Ver.2's own traces ("%sUserDB::updateResult Start", "InitNetwork : ..."): its log
// function (exe+0xa25250: two numbers, a printf format and its arguments) writes nowhere on a cabinet;
// copied to windowsloader's log. Its prologue is checked first: another build has its own address
static void idz_trace(unsigned a, unsigned b, const char *format, ...)
{
    if (!format)
        return;
    char text[1024];
    va_list ap;
    va_start(ap, format);
    int n = _vsnprintf_s(text, sizeof text, _TRUNCATE, format, ap);
    va_end(ap);
    if (n < 0)
        n = (int)strlen(text);
    while (n > 0 && (text[n - 1] == 10 || text[n - 1] == 13))
        text[--n] = 0;
    idz_race_trace(text);
    if (n > 0)
        wl_log("idz log: %s", text);
}

// Its network traces ("InitNetwork : ...") are printed only with a debug flag on: bit 0x2000 at +0x10
// of the settings the game points to from exe+0x18b54e0, set once they exist
static DWORD WINAPI idz_trace_flags(LPVOID exe)
{
    // Kept on: the game sets its settings again after its start
    void *last = NULL;
    for (;; Sleep(50))
    {
        DWORD **settings = (DWORD **)((unsigned char *)exe + 0x18B54E0);
        if (!IsBadReadPtr(settings, 8) && *settings && !IsBadWritePtr(*settings + 4, 4))
        {
            if (!((*settings)[4] & 0x2000))
            {
                (*settings)[4] |= 0x2000;
                if (last != *settings)
                    wl_log("idz: the game's network traces on (settings at %p)", (void *)*settings);
                last = *settings;
            }
        }
    }
}

// Its other traces ("%s::setSubMode (%2d -> %2d)", "setUserDBServerAddr : %s"...): a printf whose body the
// release build emptied (exe+0xfbf40, the format first); copied to the log, a line repeated only once
static void idz_trace2(const char *format, ...)
{
    if (!format || IsBadReadPtr(format, 1))
        return;
    char text[1024];
    text[0] = 0;
    va_list ap;
    va_start(ap, format);
    int n = -1;
    __try
    {
        n = _vsnprintf_s(text, sizeof text, _TRUNCATE, format, ap);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        snprintf(text, sizeof text, "(not formatted) %.200s", format);
    }
    va_end(ap);
    if (n < 0)
        n = (int)strlen(text);
    while (n > 0 && (text[n - 1] == 10 || text[n - 1] == 13))
        text[--n] = 0;
    idz_race_trace(text);
    static char last[1024];
    static volatile LONG lines;
    if (n <= 0 || !strcmp(text, last) || InterlockedIncrement(&lines) > 50000)
        return;
    memcpy(last, text, n + 1);
    wl_log("idz log2: %s", text);
}

// Which fields of the server's config (load_config, 0x5e0 bytes) the game reads: the request's
// destination (exe+0x2b3fb0, r8) watched with PAGE_GUARD once filled, each read logged once with its
// offset and the game's code (a study aid: IDZ_WATCH_CONFIG=1)
typedef char(__fastcall *IdzConfigRequest)(void *, void *, void *, char);
static IdzConfigRequest oidz_config_request;
static unsigned char *volatile g_cfgWatch;
static DWORD g_cfgSize = 0x5e0;
static DWORD g_cfgPages, g_cfgPageCount;
static unsigned g_cfgSeen[512];
static volatile LONG g_cfgSeenCount;

#ifdef _WIN64
#define CTX_IP(c) ((c)->Rip)
#define CTX_REGS(c) (unsigned long long)(c)->Rcx, (unsigned long long)(c)->Rdx, (unsigned long long)(c)->Rdi, (unsigned long long)(c)->Rsi
#else
#define CTX_IP(c) ((c)->Eip)
#define CTX_REGS(c) (unsigned long long)(c)->Ecx, (unsigned long long)(c)->Edx, (unsigned long long)(c)->Edi, (unsigned long long)(c)->Esi
#endif

static LONG CALLBACK idz_config_guard(EXCEPTION_POINTERS *ep)
{
    static __declspec(thread) int rearm;
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    unsigned char *base = g_cfgWatch;
    if (!base)
        return EXCEPTION_CONTINUE_SEARCH;
    unsigned char *page = (unsigned char *)((ULONG_PTR)base & ~(ULONG_PTR)0xFFF);
    if (code == STATUS_GUARD_PAGE_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2)
    {
        unsigned char *a = (unsigned char *)ep->ExceptionRecord->ExceptionInformation[1];
        if (a >= page && a < page + g_cfgPageCount * 0x1000)
        {
            if (a >= base && a < base + g_cfgSize)
            {
                unsigned rip = (unsigned)((unsigned char *)CTX_IP(ep->ContextRecord) - (unsigned char *)GetModuleHandleW(NULL));
                // a copy (msvcr110's memcpy, outside the exe) or a write: once per instruction; the game's
                // reads: once per field and instruction
                int inExe = rip < 0x3200000;
                unsigned key = ep->ExceptionRecord->ExceptionInformation[0] || !inExe ? (rip | 0x80000000u) : ((unsigned)(a - base) << 20 ^ rip);
                int known = 0;
                for (LONG i = 0; i < g_cfgSeenCount && i < 512; i++)
                    known |= g_cfgSeen[i] == key;
                if (!known && g_cfgSeenCount < 512)
                {
                    g_cfgSeen[InterlockedIncrement(&g_cfgSeenCount) - 1] = key;
                    char where[128];
                    CONTEXT *c = ep->ContextRecord;
                    wl_log("idz: config +0x%03x %s at %s (rcx %llx rdx %llx rdi %llx rsi %llx)", (unsigned)(a - base),
                           ep->ExceptionRecord->ExceptionInformation[0] ? "written" : "read",
                           wl_where((void *)CTX_IP(c), where, sizeof where), CTX_REGS(c));
                    (void)rip;
                }
            }
            rearm = 1;
            ep->ContextRecord->EFlags |= 0x100; // one instruction, then the guard again
            return EXCEPTION_CONTINUE_EXECUTION;
        }
    }
    if (code == EXCEPTION_SINGLE_STEP && rearm)
    {
        rearm = 0;
        DWORD old;
        VirtualProtect(page, g_cfgPageCount * 0x1000, PAGE_READWRITE | PAGE_GUARD, &old);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static DWORD WINAPI idz_config_watch(LPVOID dest)
{
    // watched at once: its filling, then its reads (and the copy elsewhere)
    unsigned char *base = (unsigned char *)dest;
    unsigned char *page = (unsigned char *)((ULONG_PTR)base & ~(ULONG_PTR)0xFFF);
    g_cfgPageCount = (DWORD)(((ULONG_PTR)(base + g_cfgSize - page) + 0xFFF) / 0x1000);
    char hex[200];
    int hn = 0;
    for (int i = 0; i < 0x40; i++)
        hn += snprintf(hex + hn, sizeof hex - hn, "%02x", base[i]);
    wl_log("idz: config at %p (first bytes %s), watched", (void *)base, hex);
    AddVectoredExceptionHandler(1, idz_config_guard);
    g_cfgWatch = base;
    DWORD old;
    VirtualProtect(page, g_cfgPageCount * 0x1000, PAGE_READWRITE | PAGE_GUARD, &old);
    Sleep(120000); // two minutes of reads, then off
    g_cfgWatch = NULL;
    VirtualProtect(page, g_cfgPageCount * 0x1000, PAGE_READWRITE, &old);
    wl_log("idz: config watch over (%ld reads logged)", g_cfgSeenCount);
    return 0;
}

static IdzConfigRequest oidz_config2_request;
static char __fastcall idz_config2_request(void *self, void *desc, void *dest, char flag)
{
    static volatile LONG once;
    char watch[WL_OPTION_VALUE_SIZE];
    wl_game_option("IDZ_WATCH_CONFIG", watch, sizeof watch);
    if (dest && atoi(watch) == 2 && !InterlockedExchange(&once, 1))
    {
        g_cfgSize = 0x240; // config 2 (load_config_b)
        CloseHandle(CreateThread(NULL, 0, idz_config_watch, dest, 0, NULL));
    }
    return oidz_config2_request(self, desc, dest, flag);
}

static char __fastcall idz_config_request(void *self, void *desc, void *dest, char flag)
{
    static volatile LONG once;
    char watch[WL_OPTION_VALUE_SIZE];
    wl_game_option("IDZ_WATCH_CONFIG", watch, sizeof watch); // read here: the settings are loaded by then
    if (dest && atoi(watch) == 1 && !InterlockedExchange(&once, 1))
        CloseHandle(CreateThread(NULL, 0, idz_config_watch, dest, 0, NULL));
    return oidz_config_request(self, desc, dest, flag);
}

// The game's network status (IDZ_WATCH_CONFIG=3): its object at [exe+0x18b58c0] (byte flags), and
// what its tests answer, logged every 15 s: 0x4b7530 (online play allowed, dl = 0 or 1), 0x4b7600,
// 0x94cfc0 on the settings ([exe+0x18b95d8]), 0x18a900 on [exe+0x18b2ac8]
typedef char(__fastcall *IdzTest1)(void *, char);
typedef char(__fastcall *IdzTest0)(void *);
static DWORD WINAPI idz_status_watch(LPVOID exeArg)
{
    unsigned char *exe = (unsigned char *)exeArg;
    for (int round = 0; round < 40; round++)
    {
        Sleep(15000);
        char watch[WL_OPTION_VALUE_SIZE];
        wl_game_option("IDZ_WATCH_CONFIG", watch, sizeof watch);
        if (atoi(watch) != 3)
            continue;
        unsigned char *net = *(unsigned char **)(exe + 0x18B58C0);
        unsigned char *settings = *(unsigned char **)(exe + 0x18B95D8);
        unsigned char *wrap = *(unsigned char **)(exe + 0x18B2AC8);
        if (!net || IsBadReadPtr(net, 0x40))
            continue;
        char hex[160];
        int hn = 0;
        for (int i = 0; i < 0x20; i++)
            hn += snprintf(hex + hn, sizeof hex - hn, "%02x", net[i]);
        int a = -1, b = -1, c = -1, d = -1, e = -1, f = -1, g = -1;
        char wx[120] = "";
        __try
        {
            f = ((IdzTest0)(exe + 0x18A920))(net); // online fully up
            g = ((IdzTest0)(exe + 0x4B75C0))(net); // [exe+0x18b2a20]->vtbl[0x68/8]
            if (wrap && *(unsigned char **)wrap)
            {
                unsigned char *w = *(unsigned char **)wrap;
                snprintf(wx, sizeof wx, "wrap +2 %d +4 %d +5 %d +1c %d +98 %d +358 %d", w[2], w[4], w[5], w[0x1c], w[0x98], w[0x358]);
            }
            a = ((IdzTest1)(exe + 0x4B7530))(net, 0);
            b = ((IdzTest1)(exe + 0x4B7530))(net, 1);
            c = ((IdzTest0)(exe + 0x4B7600))(net);
            if (settings)
                d = ((IdzTest0)(exe + 0x94CFC0))(settings);
            if (wrap)
                e = ((IdzTest0)(exe + 0x18A900))(wrap);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
        wl_log("idz: net status %s; online(0) %d online(1) %d 4b7600 %d 94cfc0 %d 18a900 %d full %d 4b75c0 %d; %s", hex, a, b, c, d, e, f, g, wx);
    }
    return 0;
}

static void idz_trace_hook(void)
{
    wl_game_japanese_text(L"msvcr110.dll");
    CloseHandle(CreateThread(NULL, 0, idz_status_watch, GetModuleHandleW(NULL), 0, NULL));
    // ALL.Net's accounting (amdaemon's AllnetAccountingCtrl, reported to Sega's <game>.amlog.sys-all.net,
    // which no longer exists for SDDF) is what keeps the game's "online" flag at 0 ([exe+0x18b58c0]+0x10,
    // set by the ALL.Net wrapper at exe+0x18a290), hence its yellow ALL.Net icon, and a game that takes
    // itself as offline: no race result sent to the UserDB (ERROR 8304 at the end of a race). Taken as up
    // (xor cl, cl made mov cl, 1)
    {
        unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
        static const unsigned char clear[2] = {0x32, 0xC9}, set[2] = {0xB1, 0x01};
        wl_patch_code(exe + 0x18A312, clear, set, 2, "ALL.Net accounting taken as up (Sega's amlog for SDDF is gone)");
    }
    // ... and the game then bills its plays (start billing exe+0x183510, accountItem exe+0x1833b0: a time
    // attack's continue) through amdaemon, whose accounting is off (windowsloader's settings: no player,
    // Accounting::getPlayer's logic exception, ERROR 4105). The game's four calls into it answer as an
    // accounting with nothing to bill: beginPlay a null handle (its callers then skip the rest),
    // putGeneralId and the item's report done
    {
        unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
        static const unsigned char beginOld[11] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48};
        static const unsigned char beginNew[11] = {0x48, 0xC7, 0x02, 0x00, 0x00, 0x00, 0x00, // mov qword [rdx], 0
                                                   0x48, 0x89, 0xD0,                         // mov rax, rdx
                                                   0xC3};                                    // ret
        wl_patch_code(exe + 0xC1A2C0, beginOld, beginNew, sizeof beginNew, "ALL.Net accounting: beginPlay, a null handle");
        static const unsigned char putOld[3] = {0x48, 0x89, 0x5C}, done[3] = {0xB0, 0x01, 0xC3}; // mov al, 1; ret
        wl_patch_code(exe + 0xC1A4C0, putOld, done, 3, "ALL.Net accounting: putGeneralId, done");
        wl_patch_code(exe + 0xC1A410, putOld, done, 3, "ALL.Net accounting: the item's report, done");
        wl_patch_code(exe + 0xC1A320, putOld, done, 3, "ALL.Net accounting: the play's billing, done");
    }
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    static const unsigned char prologue[] = {0x4C, 0x8B, 0xDC, 0x4D, 0x89, 0x43, 0x18, 0x4D, 0x89, 0x4B, 0x20};
    void *original;
    if (!memcmp(exe + 0xA25250, prologue, sizeof prologue))
    {
        wl_hook_code(exe + 0xA25250, (void *)idz_trace, &original, "the game's traces (copied to windowsloader's log)");
        CloseHandle(CreateThread(NULL, 0, idz_trace_flags, exe, 0, NULL));
    }
    static const unsigned char stub[] = {0x48, 0x89, 0x54, 0x24, 0x10, 0x4C, 0x89, 0x44, 0x24, 0x18, 0x4C, 0x89, 0x4C, 0x24, 0x20, 0xC3};
    void *original2;
    static const unsigned char request[] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20};
    if (!memcmp(exe + 0x2B3FB0, request, sizeof request))
        wl_hook_code(exe + 0x2B3FB0, (void *)idz_config_request, (void **)&oidz_config_request, "the config request (its answer's reads watched)");
    if (!memcmp(exe + 0x2B3F20, request, sizeof request))
        wl_hook_code(exe + 0x2B3F20, (void *)idz_config2_request, (void **)&oidz_config2_request, "the config 2 request (its answer's reads watched)");
    if (!memcmp(exe + 0xFBF40, stub, sizeof stub))
        wl_hook_code(exe + 0xFBF40, (void *)idz_trace2, &original2, "the game's emptied printf (copied to windowsloader's log)");
}

// ------------------------------------------------------------------------------
// Initial D THE ARCADE
// ------------------------------------------------------------------------------

// The copy's DAC folder: the first one up from the program holding AMDaemon\amdaemon.exe and the game
static int idac_root(const wchar_t *exePath)
{
    wcsncpy_s(g_root, MAX_PATH, exePath, _TRUNCATE);
    for (int up = 0; up < 6; up++)
    {
        wchar_t *slash = wcsrchr(g_root, L'\\');
        if (!slash)
            return 0;
        *slash = 0;
        wchar_t daemon[MAX_PATH], game[MAX_PATH];
        swprintf(daemon, MAX_PATH, L"%s\\AMDaemon\\amdaemon.exe", g_root);
        swprintf(game, MAX_PATH, L"%s\\WindowsNoEditor\\GameProject\\Binaries\\Win64\\%s", g_root, g_games[2].exe);
        if (GetFileAttributesW(daemon) != INVALID_FILE_ATTRIBUTES && GetFileAttributesW(game) != INVALID_FILE_ATTRIBUTES)
            return 1;
    }
    return 0;
}

static unsigned idac_crc32(const unsigned char *p, size_t n)
{
    unsigned crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++)
    {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = crc & 1 ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    return ~crc;
}

// The cabinet's DIP switches and free play, in AMFS\sysfile.dat (0x6000 bytes), as segatools'
// platform/system.c writes them (public domain): the credit block (CRC-32 of its 508 bytes after
// it, then 6 bytes, free play at +10) at 0 and 0x3000, the DIP switches' block (+8 the switches) at
// 0x2800 and 0x5800. THE ARCADE's switches: 1 the shop's delivery server (on), 2 the cabinet's type
// (on: SWDC's), 3 a single seat (on), 4 and 5 the seat's number. amdaemon makes the file at its first
// start: written from the next one
#define SYSFILE_BLOCK 512
static const wchar_t *idac_amfs(void);

// The cabinet's number in a link of PCs written in the file ([Game.idac] LINK a list of addresses and
// CABINET 1 to 4), read without the network (amdaemon's process); 0 otherwise (alone, LINK = AUTO, or
// CABINET 0: found from the PC's address by the game's process only)
static int linked_cabinet(void)
{
    char list[256];
    wl_link_option(list, sizeof list);
    const char *word = list + strspn(list, " \t");
    if (!*word || !_strnicmp(word, "OFF", 3) || !_strnicmp(word, "SOLO", 4) || !_strnicmp(word, "AUTO", 4) || *word == '0')
        return 0;
    int k = wl_game_option_int("CABINET");
    return k >= 1 && k <= 4 ? k : 0;
}

// sysfile.dat where amdaemon has it: with --write-dir, its copy in the write folder (made from the
// game's folder's when only that one exists), the game's folder left untouched. A write folder that
// cannot be written: not opened (a working copy would be one amdaemon never reads), said by `who`
static HANDLE open_sysfile(const wchar_t *path, const char *who, int *unwritable)
{
    const wchar_t *folder;
    *unwritable = wl_files_write_state(&folder) < 0;
    if (*unwritable)
    {
        wl_log("%s: the write folder cannot be written: AMFS sysfile.dat left as it is, free play and the DIP switches not set", who);
        return INVALID_HANDLE_VALUE;
    }
    wchar_t buf[MAX_PATH * 2]; // the write folder's path past MAX_PATH: \\?\...
    const wchar_t *at = wl_files_write_path(path, buf, MAX_PATH * 2);
    wl_busy_enter();
    HANDLE f = CreateFileW(at, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    wl_busy_leave();
    return f;
}

static void idac_sysfile(void)
{
    wchar_t path[MAX_PATH];
    swprintf(path, MAX_PATH, L"%s\\%s\\sysfile.dat", g_root, idac_amfs());
    int unwritable;
    HANDLE f = open_sysfile(path, "idac", &unwritable);
    if (f == INVALID_HANDLE_VALUE)
    {
        if (!unwritable)
            wl_log("idac: no AMFS sysfile.dat yet (amdaemon makes it at its first start): the DIP switches and free play from the next one");
        return;
    }
    static unsigned char data[0x6000];
    DWORD n = 0;
    if (!ReadFile(f, data, sizeof data, &n, NULL) || n != sizeof data)
    {
        wl_log("idac: AMFS sysfile.dat is not 0x6000 bytes: left as it is");
        CloseHandle(f);
        return;
    }
    // SEAT, as segatools' seat configurations set them: alone, 1 (DIP 1, the delivery server), 2 (DIP 4),
    // 3 (DIP 5), 4 (DIP 4 and 5); DIP 2 the cabinet
    char seat[8];
    wl_game_option("SEAT", seat, sizeof seat);
    // Linked (LINK, CABINET) but SEAT left alone: the seat is the cabinet's number in the link
    if ((seat[0] < '1' || seat[0] > '4') && linked_cabinet())
    {
        snprintf(seat, sizeof seat, "%d", linked_cabinet());
        wl_log("idac: SEAT alone, cabinet %s of LINK: its seat (DIP switches) taken from CABINET", seat);
    }
    unsigned char dip = seat[0] == '1' ? 0x01 : seat[0] == '2' ? 0x08 : seat[0] == '3' ? 0x10 : seat[0] == '4' ? 0x18 : 0x01 | 0x04;
    dip |= g_idacGen3 ? 0x02 : 0;
    int freePlay = wl_game_option_bool("FREE_PLAY");
    unsigned char *credit = data, *dips = data + 0x2800;
    credit[10] = (unsigned char)(freePlay ? 1 : 0);
    dips[8] = dip;
    unsigned c = idac_crc32(credit + 4, SYSFILE_BLOCK - 4), d = idac_crc32(dips + 4, SYSFILE_BLOCK - 4);
    memcpy(credit, &c, 4);
    memcpy(dips, &d, 4);
    memcpy(data + 0x3000, credit, SYSFILE_BLOCK);
    memcpy(data + 0x5800, dips, SYSFILE_BLOCK);
    SetFilePointer(f, 0, NULL, FILE_BEGIN);
    DWORD w = 0;
    WriteFile(f, data, sizeof data, &w, NULL);
    CloseHandle(f);
    wl_log("idac: AMFS sysfile.dat: DIP switches %02x (%s cabinet, seat %s), free play %s", dip, g_idacGen3 ? "SWDC" : "Initial D Zero",
           dip & 0x04 ? "alone" : seat, freePlay ? "on" : "off");
}

// SWDC's free play (its option FREE_PLAY), in its AMFS\sysfile.dat's credit block as THE ARCADE's
// above (amdaemon's system test menu sets it there too); the DIP switches left as they are
static void swdc_sysfile(void)
{
    wchar_t path[MAX_PATH];
    swprintf(path, MAX_PATH, L"%s\\AMFS\\sysfile.dat", g_root);
    int unwritable;
    HANDLE f = open_sysfile(path, "swdc", &unwritable);
    if (f == INVALID_HANDLE_VALUE)
    {
        if (!unwritable)
            wl_log("swdc: no AMFS sysfile.dat yet (amdaemon makes it at its first start): free play from the next one");
        return;
    }
    static unsigned char data[0x6000];
    DWORD n = 0;
    int freePlay = wl_game_option_bool("FREE_PLAY");
    if (!ReadFile(f, data, sizeof data, &n, NULL) || n != sizeof data)
        wl_log("swdc: AMFS sysfile.dat is not 0x6000 bytes: left as it is");
    else if (data[10] != (freePlay ? 1 : 0))
    {
        data[10] = (unsigned char)(freePlay ? 1 : 0);
        unsigned c = idac_crc32(data + 4, SYSFILE_BLOCK - 4);
        memcpy(data, &c, 4);
        memcpy(data + 0x3000, data, SYSFILE_BLOCK);
        SetFilePointer(f, 0, NULL, FILE_BEGIN);
        DWORD w = 0;
        WriteFile(f, data, sizeof data, &w, NULL);
        wl_log("swdc: AMFS sysfile.dat: free play %s", freePlay ? "on" : "off");
    }
    CloseHandle(f);
}

// Initial D Zero's free play (its option FREE_PLAY), in the Nu's EEPROM (wl_eeprom.bin) as its system
// test menu sets it: the credit record at 0x40 (0x50 bytes, a CRC-32 of the others first, a copy at
// 0x840; TeknoParrot's EEPROM_0x00000040.bin), free play at +10 as in RingEdge's and ALLS's credit
// records. A blank record (amdaemon not started yet) is left to amdaemon: free play from the next start
#define NU_CREDIT 0x40
#define NU_CREDIT_SIZE 0x50
static void nu_free_play(void)
{
    unsigned char r[NU_CREDIT_SIZE];
    DWORD n = 0;
    int freePlay = wl_game_option_bool("FREE_PLAY");
    if (!nv_io(&g_eepromNv, r, sizeof r, &n, NU_CREDIT, 0) || n != sizeof r || *(const unsigned *)r != idac_crc32(r + 4, sizeof r - 4) ||
        !*(const unsigned *)r)
    {
        wl_log("idz: no credit record in wl_eeprom.bin yet (amdaemon writes it at its first start): free play from the next one");
        return;
    }
    if (r[10] == (freePlay ? 1 : 0))
        return;
    r[10] = (unsigned char)(freePlay ? 1 : 0);
    unsigned c = idac_crc32(r + 4, sizeof r - 4);
    memcpy(r, &c, 4);
    nv_io(&g_eepromNv, r, sizeof r, &n, NU_CREDIT, 1);
    nv_io(&g_eepromNv, r, sizeof r, &n, NU_CREDIT + 0x800, 1);
    wl_log("idz: EEPROM credit record: free play %s", freePlay ? "on" : "off");
}

static void nu_daemon_link(void);

// amdaemon's: its network card when linked (nu_daemon_link), its settings, the EEPROM's free play
static void nu_daemon_settings(void)
{
    nu_daemon_link();
    amdaemon_settings();
    nu_free_play();
}

static void idac_cabinet_option(void)
{
    char v[32];
    wl_game_option("CABINET_TYPE", v, sizeof v);
    g_idacGen3 = !_stricmp(v, "SWDC");
}

// In amdaemon: its settings for a cabinet alone, the cabinet's switches
static void idac_daemon_settings(void)
{
    idac_cabinet_option();
    amdaemon_settings();
    idac_sysfile();
}

// IndRun.dll (the game's plugin, GameProject\Plugins\IndRun) and the game look at the PC they run on
// (the PC checks of JP 1.60 and later): answered as a cabinet's, by what the game asks Windows and its
// C library, without patching either. Their checks and what a failed one does:
// - the computer, user and current folder's first letters, compared to "A", "A" and "X" by wcsncmp
//   (IndRun: the race stuck at its start or over at once; the game: its network status frozen): the
//   comparison of a single letter to "A" or "X" answered equal, in both. IndRun alone is also given a
//   cabinet's computer (ACAE01A99999999), user (AppUser) and current folder (X); the game keeps the
//   PC's user, which its amdaemon library (3.10 and later) looks up as an account of this PC;
// - Windows 10 1607, 1809 or 21H2 (GetVersionExW, VerifyVersionInfoW): 1809;
// - no mouse buttons (GetSystemMetrics(SM_CMOUSEBUTTONS)), no other program running (K32EnumProcesses);
// - the date (2.50 and later): no race after a date written in each version (2.71: 2025-07-25), and a
//   marker file (xiaomi.log) keeping that verdict: IndRun's local time given in 2022, the same month,
//   day and hour, and the marker never found nor made;
// - the game's size (3.10 and later): its file's size, 3 times, plus 22725417 written in
//   GHOST\TEST_Akina_TR.gst; when the game's file differs (an unpacked copy), IndRun reads the value of
//   the game it runs with;
// - the shop's router (tenporouter.loc, 10.x.x.254: wl_allnet_game_router) and the server's address
//   (sega-initiald.net, and a URL whose length and sum its checksum knows, 2.50 and later: the
//   server's to give, ArcServer's server.allnet_hostname sdac-gm01.sega-initiald.net, found on the
//   server by allnet.cpp);
// - an ALLS board named in the registry (PlatformName): else the game opens Microsoft Edge again and
//   again once its LAN service starts; the board named, and those commands not run.
static BOOL(WINAPI *oidac_GetComputerNameW)(LPWSTR, LPDWORD);
static BOOL WINAPI idac_GetComputerNameW(LPWSTR name, LPDWORD size)
{
    static const wchar_t serial[] = L"ACAE01A99999999";
    DWORD n = (DWORD)wcslen(serial);
    if (!name || !size || *size <= n)
    {
        if (size)
            *size = n + 1;
        SetLastError(ERROR_BUFFER_OVERFLOW);
        return FALSE;
    }
    wcscpy_s(name, *size, serial);
    *size = n;
    return TRUE;
}

static BOOL(WINAPI *oidac_GetUserNameW)(LPWSTR, LPDWORD);
static BOOL WINAPI idac_GetUserNameW(LPWSTR name, LPDWORD size)
{
    static const wchar_t user[] = L"AppUser";
    DWORD n = (DWORD)wcslen(user) + 1;
    if (!name || !size || *size < n)
    {
        if (size)
            *size = n;
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    wcscpy_s(name, *size, user);
    *size = n;
    return TRUE;
}

static DWORD(WINAPI *oidac_GetCurrentDirectoryW)(DWORD, LPWSTR);
static DWORD WINAPI idac_GetCurrentDirectoryW(DWORD length, LPWSTR buffer)
{
    if (!buffer || length < 2)
        return 2;
    wcscpy_s(buffer, length, L"X");
    return 1;
}

static BOOL(WINAPI *oidac_GetVersionExW)(LPOSVERSIONINFOW);
static BOOL WINAPI idac_GetVersionExW(LPOSVERSIONINFOW v)
{
    BOOL ok = oidac_GetVersionExW(v);
    if (ok)
    {
        v->dwMajorVersion = 10;
        v->dwMinorVersion = 0;
        v->dwBuildNumber = 17763;
    }
    return ok;
}

static BOOL(WINAPI *oidac_VerifyVersionInfoW)(LPOSVERSIONINFOEXW, DWORD, DWORDLONG);
static BOOL WINAPI idac_VerifyVersionInfoW(LPOSVERSIONINFOEXW v, DWORD mask, DWORDLONG condition)
{
    BOOL ok = oidac_VerifyVersionInfoW(v, mask, condition);
    return v && v->dwBuildNumber == 17763 ? TRUE : ok;
}

static BOOL(WINAPI *oidac_K32EnumProcesses)(DWORD *, DWORD, LPDWORD);
static BOOL WINAPI idac_K32EnumProcesses(DWORD *ids, DWORD size, LPDWORD needed)
{
    if (needed)
        *needed = 0;
    return TRUE;
}

static int(WINAPI *oidac_GetSystemMetrics)(int);
static int WINAPI idac_GetSystemMetrics(int index)
{
    return index == SM_CMOUSEBUTTONS ? 0 : oidac_GetSystemMetrics(index);
}

// The first letter of the computer's or the user's name against "A", of the current folder's against
// "X". Answered equal only when a is one of those names, whole (the case aside; the folder with or
// without its last backslash), against its own letter: the game's other comparisons of a letter to "A"
// or "X" (seat, pair...), a shorter string, one that only starts as a name, or a name against the other
// letter keep their answer. The names are the PC's own (this DLL's imports are not the game's) and the
// ones given above.
// a read one character at a time, never past its first difference with name (the game's call only promises
// one readable character)
static int idac_same_name(const wchar_t *a, const wchar_t *name)
{
    size_t ln = wcslen(name), i = 0;
    if (!ln)
        return 0;
    for (; i < ln; i++)
    {
        if (!a[i])
            // a without the folder's last backslash name has ("C:\" stays as it is)
            return i == ln - 1 && name[i] == L'\\' && i > 2;
        if (towlower(a[i]) != towlower(name[i]))
            return 0;
    }
    // a whole, or with a folder's last backslash name has not
    return !a[i] || (a[i] == L'\\' && !a[i + 1]);
}

static int idac_is_pc_name(const wchar_t *a, wchar_t letter)
{
    static wchar_t computer[MAX_COMPUTERNAME_LENGTH + 1], user[257];
    static volatile LONG known;
    if (!known)
    {
        DWORD n = MAX_COMPUTERNAME_LENGTH + 1;
        if (!GetComputerNameW(computer, &n))
            computer[0] = 0;
        n = 257;
        if (!GetUserNameW(user, &n))
            user[0] = 0;
        InterlockedExchange(&known, 1);
    }
    if (letter == L'A')
        return idac_same_name(a, computer) || idac_same_name(a, user) || idac_same_name(a, L"ACAE01A99999999") || idac_same_name(a, L"AppUser");
    wchar_t folder[MAX_PATH];
    DWORD f = GetCurrentDirectoryW(MAX_PATH, folder);
    if (!f || f >= MAX_PATH)
        folder[0] = 0;
    return idac_same_name(a, folder) || idac_same_name(a, L"X");
}

static int(__cdecl *oidac_wcsncmp)(const wchar_t *, const wchar_t *, size_t);
static int __cdecl idac_wcsncmp(const wchar_t *a, const wchar_t *b, size_t n)
{
    if (n == 1 && a && b && (b[0] == L'A' || b[0] == L'X' || b[0] == L'x') && !b[1] && a[0] != b[0])
    {
        static volatile LONG logged;
        if (idac_is_pc_name(a, b[0] == L'A' ? L'A' : L'X'))
        {
            if (InterlockedIncrement(&logged) <= 6)
                wl_log("idac: \"%lc...\" (this PC's name) compared to \"%lc\": answered equal (a cabinet's)", a[0] ? a[0] : L'?', b[0]);
            return 0;
        }
        if (InterlockedIncrement(&logged) <= 6)
            wl_log("idac: \"%lc...\" compared to \"%lc\": not one of this PC's names, left as it is", a[0] ? a[0] : L'?', b[0]);
    }
    return oidac_wcsncmp(a, b, n);
}

// IndRun's local time: the year 2022, before every version's last allowed date
static struct tm *(__cdecl *oidac_localtime64)(const __time64_t *);
static struct tm *__cdecl idac_localtime64(const __time64_t *t)
{
    struct tm *r = oidac_localtime64(t);
    if (r && r->tm_year > 122)
    {
        static volatile LONG logged;
        if (!InterlockedExchange(&logged, 1))
            wl_log("idac: IndRun.dll's date %04d-%02d-%02d given in 2022 (its versions' last allowed date not passed)", r->tm_year + 1900,
                   r->tm_mon + 1, r->tm_mday);
        // 2022 has no 29 February; the day of the week and of the year made 2022's again
        r->tm_year = 122;
        if (r->tm_mon == 1 && r->tm_mday == 29)
            r->tm_mday = 28;
        struct tm c = *r;
        if (_mkgmtime64(&c) != -1)
            r->tm_wday = c.tm_wday, r->tm_yday = c.tm_yday;
    }
    return r;
}

// The game's size as IndRun expects it: 3 times its file's size, plus 22725417 (3.10 and later)
static int idac_gst_path(wchar_t *out, size_t room)
{
    wchar_t exe[MAX_PATH];
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH))
        return 0;
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(exe, GetFileExInfoStandard, &a))
        return 0;
    long long size = (long long)a.nFileSizeHigh << 32 | a.nFileSizeLow, want = 3 * size + 22725417;
    wchar_t dir[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, dir);
    if (!n || n >= MAX_PATH)
        return 0;
    swprintf(out, room, L"%swindowsloader-idac-%lld.gst", dir, size);
    if (GetFileAttributesW(out) == INVALID_FILE_ATTRIBUTES)
    {
        FILE *f = _wfopen(out, L"w");
        if (!f)
            return 0;
        fprintf(f, "%lld", want);
        fclose(f);
    }
    return 1;
}

// IndRun's files: the marker of the date never there, the game's size read from the game it runs with
static int idac_is_marker(const char *path)
{
    return path && strstr(path, "xiaomi.log") != NULL;
}

// Opened for reading only: a write to the file goes to it as asked
static int idac_reads(const char *mode)
{
    return mode && mode[0] == 'r' && !strchr(mode, '+');
}

static int idac_is_gst(const char *path)
{
    size_t n = path ? strlen(path) : 0;
    return n >= 17 && !_stricmp(path + n - 17, "TEST_Akina_TR.gst");
}

// The number at the start of a file (the game's size), -1 without one. Read by Windows, not by a C library:
// windowsloader's static one and IndRun.dll's ucrtbase.dll each have their own open files, a FILE * of one is
// not the other's
static long long idac_file_number(HANDLE h)
{
    char buf[64];
    DWORD n = 0;
    if (h == INVALID_HANDLE_VALUE)
        return -1;
    BOOL ok = ReadFile(h, buf, sizeof buf - 1, &n, NULL);
    CloseHandle(h);
    if (!ok)
        return -1;
    buf[n] = 0;
    const char *c = buf;
    while (*c == ' ' || *c == '\t' || *c == '\r' || *c == '\n')
        c++;
    if (*c < '0' || *c > '9')
        return -1;
    long long v = 0;
    for (; *c >= '0' && *c <= '9' && v < 100000000000000LL; c++)
        v = v * 10 + (*c - '0');
    return v;
}

static int idac_gst_matches(const char *path, const wchar_t *ours)
{
    long long have = idac_file_number(CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL));
    long long want = idac_file_number(CreateFileW(ours, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL));
    return have >= 0 && have == want;
}

// windowsloader's .gst's path in the ANSI code page, for IndRun.dll's own fopen / fopen_s (its FILE * then its C library's):
// its short name when the long one has characters the code page lacks. 0 when neither fits
static int idac_gst_ansi(const wchar_t *ours, char *out, int size)
{
    BOOL lossy = FALSE;
    if (WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, ours, -1, out, size, NULL, &lossy) && !lossy)
        return 1;
    wchar_t shortPath[MAX_PATH];
    DWORD n = GetShortPathNameW(ours, shortPath, MAX_PATH);
    lossy = FALSE;
    return n && n < MAX_PATH && WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, shortPath, -1, out, size, NULL, &lossy) && !lossy;
}

static errno_t(__cdecl *oidac_fopen_s)(FILE **, const char *, const char *);
static errno_t __cdecl idac_fopen_s(FILE **f, const char *path, const char *mode)
{
    if (idac_is_marker(path))
    {
        static volatile LONG logged;
        if (!InterlockedExchange(&logged, 1))
            wl_log("idac: IndRun.dll's date marker %s: not there (mode %s)", path, mode ? mode : "");
        if (f)
            *f = NULL;
        return ENOENT;
    }
    wchar_t ours[MAX_PATH];
    char oursAnsi[MAX_PATH * 2];
    if (idac_reads(mode) && idac_is_gst(path) && idac_gst_path(ours, MAX_PATH) && !idac_gst_matches(path, ours) &&
        idac_gst_ansi(ours, oursAnsi, sizeof oursAnsi))
    {
        static volatile LONG logged;
        if (!InterlockedExchange(&logged, 1))
            wl_log("idac: IndRun.dll's %s does not give this game's size: read from %S", path, ours);
        return oidac_fopen_s(f, oursAnsi, "r");
    }
    return oidac_fopen_s(f, path, mode);
}

static FILE *(__cdecl *oidac_fopen)(const char *, const char *);
static FILE *__cdecl idac_fopen(const char *path, const char *mode)
{
    if (idac_is_marker(path))
        return NULL;
    wchar_t ours[MAX_PATH];
    char oursAnsi[MAX_PATH * 2];
    if (idac_reads(mode) && idac_is_gst(path) && idac_gst_path(ours, MAX_PATH) && !idac_gst_matches(path, ours) &&
        idac_gst_ansi(ours, oursAnsi, sizeof oursAnsi))
        return oidac_fopen(oursAnsi, "r");
    return oidac_fopen(path, mode);
}

// The game's commands: Microsoft Edge (opened when the registry names no ALLS board) not run
static int(__cdecl *oidac_system)(const char *);
static int __cdecl idac_system(const char *command)
{
    if (command && strstr(command, "msedge"))
    {
        static volatile LONG logged;
        if (InterlockedIncrement(&logged) <= 3)
            wl_log("idac: the game's command %s not run (a cabinet's ALLS board opens no browser)", command);
        return 0;
    }
    return oidac_system(command);
}

static int idac_patch(HMODULE m, const char *dll, const char *func, void *replacement, void **original)
{
    void *was;
    return wl_patch_iat(m, dll, func, replacement, *original ? &was : original);
}

// The C library's functions, under any of its names
static int idac_patch_crt(HMODULE m, const char *const *dlls, const char *func, void *replacement, void **original)
{
    int n = 0;
    for (int i = 0; dlls[i]; i++)
        n += idac_patch(m, dlls[i], func, replacement, original);
    return n;
}

// The cabinet's answers in a module's imports: the game's, IndRun.dll's (its own names, folder and date)
static void idac_cabinet_imports(HMODULE m, int indrun)
{
    static const char *const string[] = {"ucrtbase.dll", "api-ms-win-crt-string-l1-1-0.dll", NULL};
    static const char *const time[] = {"ucrtbase.dll", "api-ms-win-crt-time-l1-1-0.dll", NULL};
    static const char *const stdio[] = {"ucrtbase.dll", "api-ms-win-crt-stdio-l1-1-0.dll", NULL};
    static const char *const runtime[] = {"ucrtbase.dll", "api-ms-win-crt-runtime-l1-1-0.dll", NULL};
    int n = 0;
    n += idac_patch(m, "kernel32.dll", "GetComputerNameW", (void *)idac_GetComputerNameW, (void **)&oidac_GetComputerNameW);
    n += idac_patch(m, "kernel32.dll", "GetVersionExW", (void *)idac_GetVersionExW, (void **)&oidac_GetVersionExW);
    n += idac_patch(m, "kernel32.dll", "VerifyVersionInfoW", (void *)idac_VerifyVersionInfoW, (void **)&oidac_VerifyVersionInfoW);
    n += idac_patch(m, "kernel32.dll", "K32EnumProcesses", (void *)idac_K32EnumProcesses, (void **)&oidac_K32EnumProcesses);
    n += idac_patch(m, "user32.dll", "GetSystemMetrics", (void *)idac_GetSystemMetrics, (void **)&oidac_GetSystemMetrics);
    n += idac_patch_crt(m, string, "wcsncmp", (void *)idac_wcsncmp, (void **)&oidac_wcsncmp);
    if (indrun)
    {
        n += idac_patch(m, "advapi32.dll", "GetUserNameW", (void *)idac_GetUserNameW, (void **)&oidac_GetUserNameW);
        n += idac_patch(m, "kernel32.dll", "GetCurrentDirectoryW", (void *)idac_GetCurrentDirectoryW, (void **)&oidac_GetCurrentDirectoryW);
        n += idac_patch_crt(m, time, "_localtime64", (void *)idac_localtime64, (void **)&oidac_localtime64);
        n += idac_patch_crt(m, stdio, "fopen_s", (void *)idac_fopen_s, (void **)&oidac_fopen_s);
        n += idac_patch_crt(m, stdio, "fopen", (void *)idac_fopen, (void **)&oidac_fopen);
    }
    else
        n += idac_patch_crt(m, runtime, "system", (void *)idac_system, (void **)&oidac_system);
    wl_log("idac: %s: %d of its imports given a cabinet's answers (computer, Windows, mouse, programs, names' first letters%s)",
           indrun ? "IndRun.dll" : "the game", n, indrun ? ", user, current folder, date, files" : ", commands");
}

// The fallback for a version the answers above do not cover: segatools' spike file of IndRun.dll's
// patches (patch_memory_nop module rva count, patch_memory_data module rva hex), named by INDRUN_PATCH
// (empty: none; nothing looked for), applied once it is loaded. An indrun*.txt beside amdaemon is
// not applied by itself: said in the log
static void idac_spike(HMODULE indrun)
{
    char file[WL_OPTION_VALUE_SIZE];
    wl_game_option("INDRUN_PATCH", file, sizeof file);
    if (!file[0])
    {
        wchar_t pattern[MAX_PATH];
        swprintf(pattern, MAX_PATH, L"%s\\AMDaemon\\indrun*.txt", g_root);
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(pattern, &fd);
        if (h != INVALID_HANDLE_VALUE)
        {
            wl_log("idac: %S beside amdaemon not applied (IndRun.dll answered without patches; INDRUN_PATCH = %S to apply it)", fd.cFileName, fd.cFileName);
            FindClose(h);
        }
        return;
    }
    wchar_t w[MAX_PATH], path[MAX_PATH];
    MultiByteToWideChar(CP_UTF8, 0, file, -1, w, MAX_PATH);
    if (w[0] && w[1] == L':')
        wcscpy_s(path, MAX_PATH, w);
    else
        swprintf(path, MAX_PATH, L"%s\\AMDaemon\\%s", g_root, w);
    FILE *f = _wfopen(path, L"r");
    if (!f)
    {
        wl_log("idac: IndRun.dll's patches %S cannot be read", path);
        return;
    }
    unsigned char *base = (unsigned char *)indrun;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    unsigned long long size = nt->OptionalHeader.SizeOfImage;
    char line[512];
    int done = 0, skipped = 0;
    while (fgets(line, sizeof line, f))
    {
        char module[256], hex[256];
        long long rva = 0;
        int count = 0;
        unsigned char bytes[128];
        int n = 0;
        if (sscanf(line, "patch_memory_nop %255s %lli %i", module, &rva, &count) == 3)
        {
            if (count > 0 && count <= (int)sizeof bytes)
                memset(bytes, 0x90, (n = count));
        }
        else if (sscanf(line, "patch_memory_data %255s %lli %255s", module, &rva, hex) == 3)
        {
            for (int i = 0; hex[i * 2] && hex[i * 2 + 1] && n < (int)sizeof bytes; i++)
            {
                unsigned v;
                if (sscanf(hex + i * 2, "%2x", &v) != 1)
                    break;
                bytes[n++] = (unsigned char)v;
            }
        }
        else
            continue;
        if (_stricmp(module, "indrun.dll") || n <= 0 || rva <= 0 || (unsigned long long)rva + n > size)
        {
            skipped++;
            continue;
        }
        DWORD old;
        if (VirtualProtect(base + rva, n, PAGE_EXECUTE_READWRITE, &old))
        {
            memcpy(base + rva, bytes, n);
            VirtualProtect(base + rva, n, old, &old);
            FlushInstructionCache(GetCurrentProcess(), base + rva, n);
            done++;
        }
    }
    fclose(f);
    wl_log("idac: IndRun.dll patched from %S (INDRUN_PATCH): %d patches applied, %d skipped", path, done, skipped);
}

static void idac_indrun_loaded(HMODULE m)
{
    static volatile LONG once;
    if (!m || InterlockedExchange(&once, 1))
        return;
    idac_cabinet_imports(m, 1);
    idac_spike(m);
}

// The game loads its plugins by LoadLibraryW / LoadLibraryExW (its own imports): IndRun.dll seen there
static int ends_with_indrun(LPCWSTR name)
{
    size_t n = name ? wcslen(name) : 0;
    return n >= 10 && !_wcsicmp(name + n - 10, L"IndRun.dll");
}

static HMODULE(WINAPI *oidac_LoadLibraryW)(LPCWSTR);
static HMODULE WINAPI idac_LoadLibraryW(LPCWSTR name)
{
    HMODULE m = oidac_LoadLibraryW(name);
    if (m && ends_with_indrun(name))
        idac_indrun_loaded(m);
    return m;
}

static HMODULE(WINAPI *oidac_LoadLibraryExW)(LPCWSTR, HANDLE, DWORD);
static HMODULE WINAPI idac_LoadLibraryExW(LPCWSTR name, HANDLE file, DWORD flags)
{
    HMODULE m = oidac_LoadLibraryExW(name, file, flags);
    if (m && ends_with_indrun(name) && !(flags & (LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE | LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE)))
        idac_indrun_loaded(m);
    return m;
}

// Several PCs ([Game.idz] or [Game.idac] LINK, link.cpp), as SWDC's: cabinet k is 192.168.172.(10 + k)
// (its card, its MAC address ending 05 + k - 1 for THE ARCADE, 04 + k - 1 for Initial D Zero), LINK's PC
// k; the game's broadcasts (its server box's, its matching's) go to each PC of LINK, its own included,
// instead of this PC's loopback; what it hears from PC k comes from 192.168.172.(10 + k). The servers
// the user named (TITLE_HOST) stay reachable. Returns the cabinet's number, 0 alone
static int alls_link(unsigned char macLast, const char *who)
{
    char list[32];
    wl_link_option(list, sizeof list);
    const char *word = list + strspn(list, " \t");
    if (g_game->nu && !_strnicmp(word, "AUTO", 4))
    {
        // Its server box runs on one PC, cabinet 1's: each PC must know its number before the game
        wl_log("%s: LINK = AUTO is not for Initial D Zero (its server box is cabinet 1's): write the PCs' addresses; alone", who);
        return 0;
    }
    if (!wl_link_settings(GetModuleHandleW(NULL)))
        return 0;
    wl_system_loopback_broadcast(0);
    wl_link_virtual_net_from("192.168.172", 11);
    int k = wl_link_cabinet();
    unsigned char mac[6] = {0x00, 0xD0, 0xF1, 0x01, 0x02, (unsigned char)(macLast + k - 1)};
    wl_netenv_fake(0xC0A8AC00u | (unsigned)(10 + k), 0xC0A8AC01, mac);
    wl_log("%s: shop battle, cabinet %d of %d: its card 192.168.172.%d, MAC 00:D0:F1:01:02:%02X", who, k, wl_link_count(), 10 + k, mac[5]);
    return k;
}

// In the game, once the settings are read: the motor's effects under their options
static void idac_game_settings(void)
{
    if (int k = alls_link(0x05, "idac"))
    {
        char seat[8];
        wl_game_option("SEAT", seat, sizeof seat);
        if (seat[0] >= '1' && seat[0] <= '4' && seat[0] - '0' != k)
            wl_log("idac: SEAT %s but cabinet %d in LINK: set SEAT = %d (or leave it alone) on this PC", seat, k, k);
    }
    idac_cabinet_option();
    wl_servoboard_838_15069(wl_game_option_int("FFB_CONSTANT") / 100.0, wl_game_option_int("FFB_RUMBLE") / 100.0,
                            wl_game_option_int("FFB_DAMPER") / 100.0, wl_game_option_int("FFB_CENTERING") / 100.0);
}

// THE ARCADE's AMFS: segatools' in AMDaemon (its [vfs]), else a cabinet's copy's beside App\ (the
// game in App\App\DAC: 1.70's, amfs and Option at the copy's root)
static const wchar_t *idac_amfs(void)
{
    return !has_icf(L"AMDaemon\\amfs") && has_icf(L"..\\..\\..\\amfs") ? L"..\\..\\..\\amfs" : L"AMDaemon\\amfs";
}

static void idac_setup(int daemon)
{
    // The copy's drives as segatools' [vfs] has them in AMDaemon: E: amfs, Y: AppData
    drive("E:", idac_amfs());
    drive("Y:", L"AMDaemon\\AppData");
    wl_hooks_add(g_driveHooks, sizeof g_driveHooks / sizeof g_driveHooks[0]);
    static const unsigned char mac[6] = {0x00, 0xD0, 0xF1, 0x01, 0x02, 0x05};
    wl_netenv_fake(0xC0A8AC0B, 0xC0A8AC01, mac);
    g_table = g_idacInputs;
    g_tableCount = IDZ_COUNT;
    g_idacIo4 = 1;
    wl_inputs_set_table(g_idacInputs, IDZ_COUNT);
    wl_allnet_allow_artemis(); // the title server, its matching and echo servers on the local network
    if (daemon)
    {
        wl_allnet_start(0xC0A8AC01);
        system_property();
        wl_system_virtual_dll("$amvideo", g_amvideo, 4);
        wl_vdev_register(&g_keychip);
        wl_vdev_register(&g_hwmon);
        wl_hooks_add(g_daemonHooks, sizeof g_daemonHooks / sizeof g_daemonHooks[0]);
        wl_vhid_register(&g_io4);
        InitializeCriticalSection(&g_aimeLock);
        wl_vdev_register(&g_aime);
        wl_vdev_label("COM3", WL_N("Lecteur de cartes Aime"));
        return;
    }
    // The game's boards: the motor (838-15069) on COM1, the LEDs on COM2
    wl_servoboard_register("COM1");
    wl_vdev_label("COM1", WL_N("Carte moteur du volant (838-15069)"));
    InitializeCriticalSection(&g_ledLock);
    wl_vdev_register(&g_led);
    wl_vdev_label("COM2", WL_N("Carte des lampes (837-15070)"));
    static const WlRegValue ports[] = {{"\\Device\\Serial0", REG_SZ, "COM1", 0}, {"\\Device\\Serial1", REG_SZ, "COM2", 0}};
    wl_registry_add_key("HARDWARE\\DEVICEMAP", NULL, 0);
    wl_registry_add_key("HARDWARE\\DEVICEMAP\\SERIALCOMM", ports, 2);
    // The ALLS board the game reads in the registry (its LAN service's IsPlatformTarget)
    const WlRegValue platform[] = {{"PlatformId", REG_SZ, g_game->platformId, 0}, {"PlatformName", REG_SZ, g_game->platformName, 0}};
    wl_registry_add_key("SYSTEM\\SEGA", NULL, 0);
    wl_registry_add_key("SYSTEM\\SEGA\\SystemProperty", NULL, 0);
    wl_registry_add_key("SYSTEM\\SEGA\\SystemProperty\\static", platform, 2);
    static const char *lampNames[IO4_LAMPS];
    for (int i = 0; i < IO4_LAMPS; i++)
        lampNames[i] = g_io4LampNames[i] ? wl_tr(g_io4LampNames[i]) : NULL;
    wl_outputs_name_lamps(WL_N("la carte d'E/S IO4 837-15257, via amdaemon"), lampNames, IO4_LAMPS);
    CloseHandle(CreateThread(NULL, 0, inputs_writer, NULL, 0, NULL));
    // The game and IndRun.dll: a cabinet's answers to their PC checks (IndRun.dll once the game loads it)
    HMODULE exe = GetModuleHandleW(NULL);
    idac_cabinet_imports(exe, 0);
    int a = wl_patch_iat(exe, "kernel32.dll", "LoadLibraryW", (void *)idac_LoadLibraryW, (void **)&oidac_LoadLibraryW);
    int b = wl_patch_iat(exe, "kernel32.dll", "LoadLibraryExW", (void *)idac_LoadLibraryExW, (void **)&oidac_LoadLibraryExW);
    wl_log("idac: the game's plugin loads watched for IndRun.dll: LoadLibraryW %d, LoadLibraryExW %d", a, b);
    idac_indrun_loaded(GetModuleHandleW(L"IndRun.dll"));
    // ALL.Net's title server (allnet.cpp), and the names the game looks up itself (its echo and matching
    // servers, *.sega-initiald.net) on the server; the shop's router a cabinet's, 10.x.x.254 (the game
    // checks its first and last numbers)
    wl_allnet_game();
    wl_allnet_game_names();
    wl_allnet_game_router(0x0A00ACFE);
    wl_system_loopback_broadcast(1);
}

// Initial D Zero linked ([Game.idz] LINK, alls_link): the game and its server box on each PC take the
// link; one server box serves the shop, cabinet 1's: on the other PCs it ends at once (the game of
// each cabinet finds cabinet 1's by its broadcast, sent to each PC of LINK)
static int g_nuBox;

static void nu_link_settings(void)
{
    int k = alls_link(0x04, g_nuBox ? "idz server box" : "idz");
    if (g_nuBox && k > 1)
    {
        wl_log("idz server box: cabinet %d of LINK: the shop's server box is cabinet 1's, this one ends", k);
        TerminateProcess(GetCurrentProcess(), 0);
    }
    // The game's own address, which it puts in its packets (+0x28) and its pair sends its 0x11 to
    // directly (the cabinet is recognised after 10 of them, ERROR 8402 otherwise): the card of
    // GetAdaptersInfo in 192.168.158.0, the shop's network (exe+0x4d09da), 0.0.0.0 without one.
    // Linked, the card is LINK's 192.168.172.(10 + k): that network taken in its place
    if (k && !g_nuBox)
    {
        unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
        static const unsigned char shop[6] = {0x81, 0xF9, 0x00, 0x9E, 0xA8, 0xC0}, link[6] = {0x81, 0xF9, 0x00, 0xAC, 0xA8, 0xC0};
        wl_patch_code(exe + 0x4D09DA, shop, link, 6, "idz: its own address looked for in LINK's 192.168.172.0, not the shop's 192.168.158.0");
    }
}

// amdaemon linked: the cabinet's card as the game's (alls_link), cabinet k's 192.168.172.(10 + k),
// its MAC ending 04 + k - 1, as the game's own card (cabinet 1's on both otherwise)
static void nu_daemon_link(void)
{
    int k = wl_link_number();
    if (k < 2)
        return;
    unsigned char mac[6] = {0x00, 0xD0, 0xF1, 0x01, 0x02, (unsigned char)(0x04 + k - 1)};
    wl_netenv_fake(0xC0A8AC00u | (unsigned)(10 + k), 0xC0A8AC01, mac);
    wl_log("idz: amdaemon, cabinet %d of LINK: its card 192.168.172.%d, MAC 00:D0:F1:01:02:%02X", k, 10 + k, mac[5]);
}

// Sega Nu's Initial D Arcade Stage Zero: amdaemon with the JVS board, the game with its controls,
// the shop's server box (ServerBoxD8_Nu_x64.exe, the cabinets' link to the game's online server)
static void nu_setup(int daemon, int box)
{
    // The copy's drives as TeknoParrot keeps them: Y:\SDDF the game's data, E: AMFS (the system's
    // files, ICF1 and ICF2). Without them there, segatools' amfs beside app\ (Initial D Zero v1.31's
    // copy: app\package the game's folder)
    wchar_t tp[MAX_PATH];
    swprintf(tp, MAX_PATH, L"%s\\TeknoParrot\\AMFS", g_root);
    int teknoparrot = GetFileAttributesW(tp) != INVALID_FILE_ATTRIBUTES;
    const wchar_t *amfs = teknoparrot ? L"TeknoParrot\\AMFS" : L"AMFS";
    if (!has_icf(amfs) && has_icf(L"..\\..\\amfs"))
        amfs = L"..\\..\\amfs";
    drive("E:", amfs);
    drive("Y:", teknoparrot ? L"TeknoParrot\\Y" : L"Y");
    wl_hooks_add(g_driveHooks, sizeof g_driveHooks / sizeof g_driveHooks[0]);
    static const unsigned char mac[6] = {0x00, 0xD0, 0xF1, 0x01, 0x02, 0x04};
    wl_netenv_fake(0xC0A8AC0B, 0xC0A8AC01, mac);
    g_table = g_idzInputs;
    g_tableCount = IDZ_COUNT;
    wl_inputs_set_table(g_idzInputs, IDZ_COUNT);
    wl_allnet_allow_artemis(); // the UserDB, which the game and its server box join
    if (daemon)
    {
        wl_allnet_start(0xC0A8AC01);
        system_property();
        wl_system_virtual_dll("$amvideo", g_amvideo, 4);
        wl_vdev_register(&g_keychip);
        wl_vdev_register(&g_hwmon);
        wl_hooks_add(g_daemonHooks, sizeof g_daemonHooks / sizeof g_daemonHooks[0]);
        wl_jvs_register(&g_idzJvs);
        wl_vdev_interface(&g_jvsGuid, g_idzJvs.port);
        wl_vdev_register(&g_nuSram);
        wl_vdev_interface(&g_sramGuid, g_nuSram.name);
        wl_vdev_register(&g_nuEeprom);
        wl_vdev_interface(&g_eepromGuid, g_nuEeprom.name);
        wl_vdev_register(&g_nuDs);
        wl_vdev_interface(&g_dsGuid, g_nuDs.name);
        wl_vdev_register(&g_nuGpio);
        wl_vdev_interface(&g_gpioGuid, g_nuGpio.name);
        InitializeCriticalSection(&g_aimeLock);
        g_aime.name = g_game->aimePort;
        wl_vdev_register(&g_aime);
        wl_vdev_label(g_aime.name, WL_N("Lecteur de cartes Aime"));
        wl_game_on_settings(nu_daemon_settings);
        return;
    }
    // The game and the server box find each other by broadcasts: here, this PC's (linked, each PC of
    // LINK's: nu_link_settings)
    wl_system_loopback_broadcast(1);
    g_nuBox = box;
    wl_game_on_settings(nu_link_settings);
    // Both open the PC's DirectInput game controllers (exclusively, asked again at each frame) and its
    // keyboard, next to the JVS board, as Initial D 6 to 8 do (ringedge.cpp): a button counted twice,
    // the wheel taken. The controls are the JVS board's
    wl_dinput_hide_controllers();
    wl_dinput_quiet_keyboard();
    if (box)
    {
        wl_display_hidden(); // its window, a view of the shop's server, is not the cabinet's
        return;
    }
    idz_trace_hook();
    // The same lamps as SWDC's, as its OUTPUT TEST lights them one by one
    wl_outputs_name_lamps(WL_N("la carte JVS 837-14572, via amdaemon"), g_swdcLampNames, IO4_LAMPS);
    wl_outputs_declare_lamps(IDZ_LAMPS);
    wl_outputs_lamp_outputs(g_swdcLampOutputs, IO4_LAMPS);
    g_lampBytes = (IDZ_LAMPS + 7) / 8;
    CloseHandle(CreateThread(NULL, 0, inputs_writer, NULL, 0, NULL));
    // A board of the 837-15070 family on COM11 (the game opens \\.\COM11 at its start): the same
    // frames as SWDC's LED board, its address 11
    InitializeCriticalSection(&g_ledLock);
    g_led.name = "COM11";
    wl_vdev_register(&g_led);
    wl_vdev_label("COM11", WL_N("Carte des lampes (837-15070)"));
    led_declare();
    // The wheel's motor on COM1, opened at the game's start: Sega's servoboard, as Initial D 6 to 8's
    wl_servoboard_register("COM1");
}

// A folder and the ones above it made (inside wl_busy_enter: windowsloader's own, the path
// already the right one)
static void make_folders(const wchar_t *path)
{
    wchar_t p[MAX_PATH * 2];
    if (wcscpy_s(p, MAX_PATH * 2, path))
        return;
    for (wchar_t *s = p + 3; *s; s++)
        if (*s == L'\\' || *s == L'/')
        {
            wchar_t c = *s;
            *s = 0;
            CreateDirectoryW(p, NULL);
            *s = c;
        }
    CreateDirectoryW(p, NULL);
}

// Where windowsloader makes a file or folder of the game's: in the write folder when there is one
// (its copy's place there), beside the game without one; NULL when it cannot be written
static const wchar_t *swdc_place(const wchar_t *path, wchar_t *buf, size_t size)
{
    const wchar_t *folder;
    int state = wl_files_write_state(&folder);
    if (state < 0)
        return NULL;
    return state ? wl_files_write_path(path, buf, size) : path;
}

static int g_swdcDaemon;

// The cabinet's network card, in the keychip's subnet (serverIpIpv4): 192.168.172.11, the gateway .1
// (segatools' netenv defaults); a MAC address of SEGA's (00:D0:F1)
static const unsigned char g_swdcMac[6] = {0x00, 0xD0, 0xF1, 0x01, 0x02, 0x04};

// Once the settings (and the write folder) are known: amdaemon's own, then the drives' folders and
// the main cabinet's empty LanServer.dat (the only cabinet here: the game knows it by that file)
static void swdc_settings(void)
{
    // Several PCs ([Game.swdc] LINK, read here: the options are known), in the game's process: see
    // wl_game_alls
    if (!g_swdcDaemon && wl_link_settings(GetModuleHandleW(NULL)))
    {
        wl_system_loopback_broadcast(0);
        wl_link_virtual_net_from("192.168.172", 11);
        int k = wl_link_cabinet();
        unsigned char macK[6];
        memcpy(macK, g_swdcMac, 6);
        macK[5] = (unsigned char)(g_swdcMac[5] + k - 1);
        wl_netenv_fake(0xC0A8AC00u | (unsigned)(10 + k), 0xC0A8AC01, macK);
        wl_log("alls: link cabinet %d of %d (192.168.172.%d)%s", k, wl_link_count(), 10 + k, k == 1 ? ", the main one" : "");
    }
    if (g_swdcDaemon)
    {
        amdaemon_settings();
        swdc_sysfile(); // free play in amdaemon's sysfile.dat
    }
    wchar_t buf[MAX_PATH * 2], lanServer[MAX_PATH];
    const wchar_t *at;
    wl_busy_enter();
    for (int i = 0; i < g_driveCount; i++)
        if ((at = swdc_place(g_driveFolders[i], buf, MAX_PATH * 2)) != NULL)
            make_folders(at);
    swprintf(lanServer, MAX_PATH, L"%s\\Y\\SDDS\\LanServer.dat", g_root);
    // LanServer.dat: the game's process only (it knows whether it is linked, and which cabinet)
    if (g_swdcDaemon)
        ;
    else if ((at = swdc_place(lanServer, buf, MAX_PATH * 2)) != NULL)
    {
        wchar_t parent[MAX_PATH * 2];
        wcscpy_s(parent, MAX_PATH * 2, at);
        wchar_t *slash = wcsrchr(parent, L'\\');
        if (slash)
        {
            *slash = 0;
            make_folders(parent);
        }
        // Linked ([Game.swdc] LINK), cabinet 1 is the main one: the others have no LanServer.dat
        if (wl_link_count() && wl_link_cabinet() != 1)
            DeleteFileW(at);
        else
        {
            HANDLE f = CreateFileW(at, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
            if (f != INVALID_HANDLE_VALUE)
                CloseHandle(f);
        }
    }
    else
        wl_log("alls: the write folder cannot be written: the drives' folders and LanServer.dat not made");
    wl_busy_leave();
}

int wl_game_alls(const wchar_t *exePath, const char **name, const char **title)
{
    const wchar_t *base = wcsrchr(exePath, L'\\');
    base = base ? base + 1 : exePath;
    int daemon = !_wcsicmp(base, L"amdaemon.exe"), box = !_wcsicmp(base, L"ServerBoxD8_Nu_x64.exe");
    g_game = NULL;
    if (daemon || box || !_wcsicmp(base, g_games[1].exe))
        g_game = nu_root(exePath) ? &g_games[1] : NULL;
    if (!g_game && (daemon || !_wcsicmp(base, g_games[2].exe)) && idac_root(exePath))
        g_game = &g_games[2];
    if (!g_game && (daemon || !_wcsicmp(base, g_games[0].exe)) && find_root(exePath))
        g_game = &g_games[0];
    if (!g_game)
        return 0;
    *name = g_game->name;
    *title = g_game->title;
    wl_log("game: %s (Sega %s), %s", *title, g_game->nu ? "Nu" : "ALLS",
           daemon ? "amdaemon.exe, the platform's service" : box ? "the shop's server box" : "the game");
    if (IS_IDAC)
    {
        wl_game_set_boards("Controls on USB I/O board, Sega 837-15257 \"IO4\", H shifter (amdaemon)", "Motor board: Sega 838-15069 (COM1, the game)");
        wl_game_use_options("idac");
        wl_game_option_hooks("AIME_ACCESS_CODE", aime_access_apply, NULL);
        wl_game_on_settings(daemon ? idac_daemon_settings : idac_game_settings);
        idac_setup(daemon);
        return 1;
    }
    if (g_game->nu)
    {
        wl_game_set_boards("Controls on JVS board, Sega 837-14572, JVS 3.0 (mxjvs driver, amdaemon)", "Motor board: (the game)");
        wl_game_use_options("idz");
        wl_game_option_hooks("AIME_ACCESS_CODE", aime_access_apply, NULL);
        if (daemon)
            wl_game_on_settings(nu_daemon_settings);
        nu_setup(daemon, box);
        return 1;
    }
    g_table = g_inputs;
    g_tableCount = IN_COUNT;
    wl_game_set_boards("Controls on USB I/O board, Sega 837-15257 \"IO4\" (amdaemon)", "Motor board: (COM1, the game)");
    wl_game_use_options("swdc");
    wl_game_option_hooks("AIME_ACCESS_CODE", aime_access_apply, NULL);
    // Unreal Engine 4's launch refuses a screen under 640x480 (GetSystemMetrics, +0x7fe61f: "The
    // current resolution is too low to run this game"); in its full screen window it draws at the
    // screen's size: told 1280x720, its 16:9 picture (vscreen.h)
    wl_vscreen_minimum(1280, 720);
    wl_game_on_settings(swdc_settings);
    drive("D:", L"D");
    drive("E:", L"AMFS");
    drive("Y:", L"Y");
    wl_hooks_add(g_driveHooks, sizeof g_driveHooks / sizeof g_driveHooks[0]);
    g_swdcDaemon = daemon;
    wl_netenv_fake(0xC0A8AC0B, 0xC0A8AC01, g_swdcMac); // the cabinet's card (g_swdcMac)
    if (daemon)
    {
        // ALL.Net and the Aime server, on this PC (allnet.cpp)
        wl_allnet_start(0xC0A8AC01);
        system_property();
        wl_system_virtual_dll("$amvideo", g_amvideo, 4);
        wl_vdev_register(&g_keychip);
        wl_vdev_register(&g_hwmon);
        wl_hooks_add(g_daemonHooks, sizeof g_daemonHooks / sizeof g_daemonHooks[0]);
        wl_inputs_set_table(g_inputs, IN_COUNT);
        wl_vhid_register(&g_io4);
        InitializeCriticalSection(&g_vfdLock);
        wl_vdev_register(&g_vfd);
        wl_vdev_label("COM4", WL_N("Afficheur du lecteur de paiement (VFD)"));
        InitializeCriticalSection(&g_aimeLock);
        wl_vdev_register(&g_aime);
        wl_vdev_label("COM3", WL_N("Lecteur de cartes Aime"));
    }
    else
    {
        // The game's own boards: the wheel's motor on COM1, Sega's servoboard protocol
        // (segatools' board/ffb.c); the LEDs' on COM2
        wl_servoboard_register("COM1");
        InitializeCriticalSection(&g_ledLock);
        wl_vdev_register(&g_led);
        wl_vdev_label("COM2", WL_N("Carte des lampes (837-15070)"));
        InitializeCriticalSection(&g_dashLock);
        wl_vdev_register(&g_dash);
        wl_vdev_label("COM20", WL_N("Tableau de bord (838-15415)"));
        // Windows' list of the serial ports, which Unreal's SerialPort plugin reads
        // (GetPortNames): the cabinet's, not the PC's
        static const WlRegValue ports[] = {{"\\Device\\Serial0", REG_SZ, "COM1", 0},
                                           {"\\Device\\Serial1", REG_SZ, "COM2", 0},
                                           {"\\Device\\VCP0", REG_SZ, "COM20", 0}};
        wl_registry_add_key("HARDWARE\\DEVICEMAP", NULL, 0);
        wl_registry_add_key("HARDWARE\\DEVICEMAP\\SERIALCOMM", ports, 3);
        wl_inputs_set_table(g_inputs, IN_COUNT);
        wl_outputs_name_lamps(WL_N("la carte d'E/S IO4 837-15257, via amdaemon"), g_swdcLampNames, IO4_LAMPS);
        wl_outputs_lamp_outputs(g_swdcLampOutputs, IO4_LAMPS);
        // The cabinet the game plays, as its command line says (the launcher's -launch= from the
        // option CABINET, or one given by hand): the full cabinet's dashboard and LED board send
        // their own outputs too
        const wchar_t *cmdLine = GetCommandLineW();
        int mini = cmdLine && wcsstr(cmdLine, L"-launch=MiniCabinet") != NULL;
        wl_log("alls: the game plays %s", mini ? "a mini cabinet (-launch=MiniCabinet)" : "a full cabinet: its dashboard's and LED board's outputs");
        if (!mini)
        {
            dash_declare();
            led_declare();
        }
        CloseHandle(CreateThread(NULL, 0, inputs_writer, NULL, 0, NULL));
        // The title server's connections to this PC's server, with its AES key (allnet.cpp)
        wl_allnet_game();
        wl_allnet_allow_artemis(); // ArcServer (TITLE_SERVER=ARTEMIS) reachable when linked too (link.cpp)
        // Several PCs ([Game.swdc] LINK, link.cpp): cabinet k is 192.168.172.(10 + k), LINK's PC k
        // (its card's address, MainDetector's broadcast to 192.168.172.255 to each PC of LINK, the
        // matching server's and the cabinets' peer-to-peer packets translated both ways). Cabinet 1
        // is the main one: the others lose LanServer.dat. Alone, the main cabinet finds itself by
        // its broadcast (UMainDetector, UDP 40257 to 192.168.172.255): it hears its own ("CONNECT
        // MAIN CABINET")
        // ... set up in swdc_settings, once LINK can be read; alone until then
        wl_system_loopback_broadcast(1);
    }
    return 1;
}
