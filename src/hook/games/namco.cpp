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

// Namco System ES3: Mario Kart Arcade GP DX, MK_AGP3_FINAL.exe (x86, Direct3D 9Ex, relocated: the
// offsets below are from its base), v1.18 and v1.10 (2015), told by the program's build date (its
// PE header's: 0x5FB222AA, 0x55A38B64). Another version (1.06 USA...) has its functions elsewhere:
// the code changes below are not made there, only the boards are played.
// v1.10 has the same key, authentication and offline functions at other places (found by the
// key's interface GUID, the "last_auth.bin" they read, the same bytes) and its card reader on COM4
// instead of bngrw.dll. Being worked on:
// - ShareK, the cabinet's content distribution, is reached through a .NET COM class of ipccl.dll
//   that the cabinet registers (RegAsm, project.ps1): windowsloader leaves the registry alone, the
//   class is missing and the game's handler of that failure reads a null pointer: the ShareK
//   client is not started (+0x7e80d, the test of its flag made a jump);
// - the game takes the first DirectInput game controller as its wheel (vJoy on the test PC): a
//   wheel of windowsloader's is the only one listed.

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <unknwn.h>
#include <intrin.h>
#undef small // rpcndr.h's
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "camera.h"
#include "nfcreader.h"
#include "ffb.h"
#include "game.h"
#include "hooks.h"
#include "inputs.h"
#include "jvs.h"
#include "lang.h"
#include "link.h"
#include "log.h"
#include "outputs.h"
#include "settings.h"
#include "vdev.h"
#include "vdinput.h"

enum
{
    IN_STEERING,
    IN_GAS,
    IN_BRAKE,
    IN_BUTTONS,
    IN_ITEM = IN_BUTTONS,
    IN_MARIO,
    IN_START,
    IN_COIN,
    IN_TEST,
    IN_SERVICE,
    IN_UP,
    IN_DOWN,
    IN_ENTER,
    IN_CARD,
    IN_COUNT
};

static WlInput g_inputs[IN_COUNT] = {
    {"Steering", "P1_Steer", WL_INPUT_AXIS, 0, 65535, 32768},
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 0, 65535, 0},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 0, 65535, 0},
    {"Item", "Action", WL_INPUT_SWITCH, 0, 1, 0},
    {"Mario", "Nitro", WL_INPUT_SWITCH, 0, 1, 0},
    {"Start", "P1_Start", WL_INPUT_SWITCH, 0, 1, 0},
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0},
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuUp", "SelectUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuDown", "SelectDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Enter", "SelectEnter", WL_INPUT_SWITCH, 0, 1, 0},
    {"Card", "P1_Card", WL_INPUT_SWITCH, 0, 1, 0},
};
static WlInput *g_cardInput = &g_inputs[IN_CARD]; // the Banapass card's key (bng_wait_touch); Wangan 6: its own

static void fill_wheel(unsigned short axes[WL_VDINPUT_AXES], unsigned char *buttons)
{
    axes[0] = (unsigned short)wl_input_get(&g_inputs[IN_STEERING]);
    axes[1] = (unsigned short)wl_input_get(&g_inputs[IN_GAS]);
    axes[2] = (unsigned short)wl_input_get(&g_inputs[IN_BRAKE]);
    for (int i = 0; i < 6; i++)
        buttons[i] = (unsigned char)(wl_input_get(&g_inputs[IN_BUTTONS + i]) != 0);
}

static const WlVirtualJoystick g_wheel = {"Namco Steering Wheel", 0x0B9A, 0x0001, 8, fill_wheel};

// The cabinet's JVS board on COM3 at 115200 bauds (the game's JVS library, +0x4ac1b0, its host
// "NBGI.;WinArc;Ver2.01;JPN"; the sense line as Taito's: CTS off until every board has its
// address, +0x4ac636), Namco's NA-JV, 10-bit analog channels. Its layout, seen in the game's switch
// test: the test switch in the system byte (a switch: the test menu lasts while it is on), Service
// 0x4000, the select switch up 0x2000 and down 0x1000, Enter 0x0200, the item button 0x0020 (0x0010
// too), the Mario button 0x0002; Start 0x8000 has no use. Steering (left low), accelerator, brake
// on channels 0, 1, 2, against the calibration of the test menu's "analog volume" page.
static int g_brakeSwitch; // Mario Kart Arcade GP DX v1.05 and v1.06: their test switch and their brake

static void jvs_state(WlJvsState *s)
{
    static int coinWas;
    static unsigned short coins;
    int coin = wl_input_get(&g_inputs[IN_COIN]);
    if (coin && !coinWas)
        coins++;
    coinWas = coin;
    int test = wl_input_get(&g_inputs[IN_TEST]);
    if (g_brakeSwitch)
    {
        // They leave their test menu as soon as the switch opens (a slide switch on the cabinet):
        // a push turns it on, the next off (Nono's patch)
        static int testWas, testOn;
        if (test && !testWas)
            testOn = !testOn;
        testWas = test;
        test = testOn;
    }
    s->system = test ? 0x80 : 0;
    static const struct
    {
        int input;
        unsigned short bit;
    } bits[] = {{IN_START, 0x8000}, {IN_SERVICE, 0x4000}, {IN_UP, 0x2000}, {IN_DOWN, 0x1000},
                {IN_ENTER, 0x0200}, {IN_ITEM, 0x0020}, {IN_MARIO, 0x0002}};
    for (int i = 0; i < (int)(sizeof bits / sizeof bits[0]); i++)
        if (wl_input_get(&g_inputs[bits[i].input]))
            s->player[0] |= bits[i].bit;
    s->coins[0] = coins;
    s->analog[0] = (unsigned short)wl_input_get(&g_inputs[IN_STEERING]);
    s->analog[1] = (unsigned short)wl_input_get(&g_inputs[IN_GAS]);
    s->analog[2] = (unsigned short)wl_input_get(&g_inputs[IN_BRAKE]);
    // Their brake is a switch (their switch test: BRAKE ON/OFF; Nono's patch): the pedal past half way
    if (g_brakeSwitch && s->analog[2] > 0x8000)
        s->player[0] |= 0x0080;
}

static void jvs_output(const unsigned char *data, int length)
{
    static unsigned char was[8];
    if (length > 8)
        length = 8;
    if (memcmp(was, data, length))
    {
        static int logged;
        if (logged++ < 40)
            wl_log("namco: JVS outputs %02x %02x %02x %02x", length > 0 ? data[0] : 0, length > 1 ? data[1] : 0, length > 2 ? data[2] : 0, length > 3 ? data[3] : 0);
        memcpy(was, data, length);
    }
}

// Namco's own JVS commands, after the board's identity, and the replies the game's JVS library
// reads (its parser of a poll's reply, +0x4adf90, and of the start's, +0x4aefa0):
// - 0x70 0x18 "PL" then 0x02 and 2 bytes, 0x14 and 1 byte, or 0x80 and 1 byte (built at +0x4af6b1
//   and +0x4af7c1): report 01 and one byte (kept at +0x36b of the board's state, not read again;
//   01 as TeknoParrot gives). The start's "70 18 PL 14 xx" is followed by "70 18 PL 80 yy" when
//   yy is set, else by 6 bytes left in the game's buffer (its length is fixed): skipped, the game
//   checks only the first reply;
// - a serial link through the board: 0x70 0x16 and 2 bytes sets it up (report only), 0x70 0x05, a
//   count and the bytes sends (report 01, 01, then 00: sent), 0x70 0x15 and 2 bytes reads (report
//   01, a count, the bytes; "70 15 00 FF", the first after 0x16, wants a count of 0). Nothing is on
//   it here: count 0;
// - 0x78, 0x79, 0x7A, 14 bytes each: the cabinet's LEDs (below), 0x7F alone: report only;
// - 0x7D, 0x7E, 14 bytes each (v1.06, all lit in its attract mode, Nono's patch): report only.
//
// The LEDs (Mario Kart Arcade GP DX's, seen in its attract mode): 9 RGB LEDs a command, 4 bits a
// colour, 27 nibbles from the first byte's high one, then 4 bits of padding (all lit: FF... F0);
// the strip is symmetrical (LED 0 as LED 8), 0x78 and 0x79 the same. Sent to the network outputs
// as led<n>_r, _g and _b (0-15), n 0 to 26 (0x78 LEDs 0 to 8...), the colours' order supposed
#define NAMCO_LEDS 27
static int g_ledValue = -1; // led0_r's number in the network outputs, -1 when the game has none

static void namco_leds_declare(void)
{
    static const char *const colour[3] = {"r", "g", "b"}, *const label[3] = {WL_N("rouge"), WL_N("vert"), WL_N("bleu")};
    for (int led = 0; led < NAMCO_LEDS; led++)
        for (int c = 0; c < 3; c++)
        {
            char name[32], about[128];
            snprintf(name, sizeof name, "led%d_%s", led, colour[c]);
            snprintf(about, sizeof about, wl_tr("LED %d (commande JVS %02X, la %de), %s (ordre supposé), 0 éteint à 15"), led, 0x78 + led / 9,
                     led % 9 + 1, wl_tr(label[c]));
            int i = wl_outputs_declare_value(name, wl_tr("intensité (0-15)"), about);
            if (!led && !c)
                g_ledValue = i;
        }
}

static void namco_leds(const unsigned char *p)
{
    if (g_ledValue < 0)
        return;
    int first = (p[0] - 0x78) * 9 * 3;
    for (int k = 0; k < 27; k++)
        wl_outputs_value(g_ledValue + first + k, k % 2 ? p[1 + k / 2] & 0x0F : p[1 + k / 2] >> 4);
}

static int namco_vendor(const unsigned char *p, int n, unsigned char *r, int *k)
{
    int used = 0, data = -1, data2 = -1;
    if (p[0] == 0x70 && n >= 2)
    {
        if (p[1] == 0x18 && n >= 5 && p[2] == 'P' && p[3] == 'L')
        {
            used = p[4] == 0x02 ? 7 : p[4] == 0x14 || p[4] == 0x80 ? 6 : 0;
            data = 0x01;
            if (p[4] == 0x14 && used < n && p[used] != 0x70) // the start's, with the buffer's leftovers
                used = n;
        }
        else if (p[1] == 0x16)
            used = 4;
        else if (p[1] == 0x15)
            used = 4, data = 0x00;
        else if (p[1] == 0x05 && n >= 3)
            used = 3 + p[2], data = 0x01, data2 = 0x00;
    }
    else if (p[0] >= 0x78 && p[0] <= 0x7A)
    {
        used = 15;
        if (n >= 15)
            namco_leds(p);
    }
    else if (p[0] == 0x7D || p[0] == 0x7E)
        used = 15; // unknown, they would make the whole poll's reply an error
    else if (p[0] == 0x7F)
        used = 1;
    if (!used || used > n)
    {
        static int logged;
        if (logged++ < 20)
            wl_log_hex("namco: JVS command not known", p, n);
        return 0;
    }
    static int seen[256];
    unsigned char id = p[0] == 0x70 ? p[1] : p[0];
    if (!seen[id]++)
        wl_log_hex("namco: JVS command", p, used);
    static int sends;
    if (p[0] == 0x70 && p[1] == 0x05 && sends++ < 40)
        wl_log_hex("namco: JVS serial link, sent", p + 3, p[2]);
    r[(*k)++] = 0x01;
    if (data >= 0)
        r[(*k)++] = (unsigned char)data;
    if (data2 >= 0)
        r[(*k)++] = (unsigned char)data2;
    return used;
}

static WlJvsBoard g_jvs = {"COM3", "namco ltd.;NA-JV;Ver6.01;JPN,Multipurpose.", 1, 2, 2, 8, 10, 16, jvs_state, jvs_output, 1, NULL, namco_vendor};

// Wangan Midnight 5's controls, its own table: no Start nor item buttons (the accelerator confirms,
// the steering chooses), the shift lever, the view and interruption buttons. The same NA-JV board
// as Mario Kart's; the layout read in the game's switch test (スイッチテスト): the test switch in the
// system byte, Service 0x4000, select up 0x2000 and down 0x1000, Enter 0x0200, the view button
// (視点切替) 0x0002, the interruption button (乱入切替) 0x0001, steering, accelerator, brake on
// channels 0 to 2. The shift lever (シフト) is an H read by four switches: 0x0080 up, 0x0040 down,
// 0x0020 left, 0x0010 right; 1 up-left, 2 down-left, 3 up, 4 down, 5 up-right, 6 down-right, none
// neutral. Its gears: held (Gear1..Gear6, an H shifter), or stepped (ShiftUp, ShiftDown, a
// sequential shifter or keys), [Game.wmmt5] HOLD_GEAR keeping a held gear once let go.
// WL_WMMT5_PROBE: one more input per bit of player 1's two switch bytes, for the switch test
enum
{
    W_STEERING,
    W_GAS,
    W_BRAKE,
    W_VIEW,
    W_INTERRUPT,
    W_SHIFT_UP,
    W_SHIFT_DOWN,
    W_GEAR1,
    W_COIN = W_GEAR1 + 6,
    W_TEST,
    W_SERVICE,
    W_UP,
    W_DOWN,
    W_ENTER,
    W_CARD, // Wangan 6's Banapass card (bngrw.dll), Insert by default
    W_PROBE,
    W_COUNT = W_PROBE + 16
};

static WlInput g_wmmt5Inputs[W_COUNT] = {
    {"Steering", "P1_Steer", WL_INPUT_AXIS, 0, 65535, 32768},
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 0, 65535, 0},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 0, 65535, 0},
    {"View", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"Interruption", "Action", WL_INPUT_SWITCH, 0, 1, 0},
    {"ShiftUp", "GearUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"ShiftDown", "GearDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear1", "Gear1", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear2", "Gear2", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear3", "Gear3", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear4", "Gear4", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear5", "Gear5", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear6", "Gear6", WL_INPUT_SWITCH, 0, 1, 0},
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0},
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuUp", "SelectUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuDown", "SelectDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Enter", "SelectEnter", WL_INPUT_SWITCH, 0, 1, 0},
    {"Card", "P1_Card", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bit0", "Probe0", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bit1", "Probe1", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bit2", "Probe2", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bit3", "Probe3", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bit4", "Probe4", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bit5", "Probe5", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bit6", "Probe6", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bit7", "Probe7", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bit8", "Probe8", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bit9", "Probe9", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bit10", "Probe10", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bit11", "Probe11", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bit12", "Probe12", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bit13", "Probe13", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bit14", "Probe14", WL_INPUT_SWITCH, 0, 1, 0},
    {"Bit15", "Probe15", WL_INPUT_SWITCH, 0, 1, 0},
};
static int g_wmmt5Probe;
static volatile LONG g_holdGear; // [Game.wmmt5] HOLD_GEAR

// The gear engaged, 0 for neutral: a held H position first; else the stepped gear, which ShiftUp
// and ShiftDown move (1 to 6, down from 1 to neutral) and, with HOLD_GEAR, the last H position sets
static int wmmt5_gear(void)
{
    static int stepped, upWas, downWas;
    int held = 0;
    for (int g = 0; g < 6; g++)
        if (wl_input_get(&g_wmmt5Inputs[W_GEAR1 + g]))
            held = g + 1;
    int up = wl_input_get(&g_wmmt5Inputs[W_SHIFT_UP]) != 0, down = wl_input_get(&g_wmmt5Inputs[W_SHIFT_DOWN]) != 0;
    if (up && !upWas && stepped < 6)
        stepped++;
    if (down && !downWas && stepped > 0)
        stepped--;
    upWas = up, downWas = down;
    if (held && g_holdGear)
        stepped = held;
    return held ? held : stepped;
}

static void wmmt5_state(WlJvsState *s)
{
    static int coinWas;
    static unsigned short coins;
    int coin = wl_input_get(&g_wmmt5Inputs[W_COIN]);
    if (coin && !coinWas)
        coins++;
    coinWas = coin;
    s->system = wl_input_get(&g_wmmt5Inputs[W_TEST]) ? 0x80 : 0;
    static const struct
    {
        int input;
        unsigned short bit;
    } bits[] = {{W_SERVICE, 0x4000}, {W_UP, 0x2000}, {W_DOWN, 0x1000}, {W_ENTER, 0x0200}, {W_VIEW, 0x0002}, {W_INTERRUPT, 0x0001}};
    for (int i = 0; i < (int)(sizeof bits / sizeof bits[0]); i++)
        if (wl_input_get(&g_wmmt5Inputs[bits[i].input]))
            s->player[0] |= bits[i].bit;
    // The H's four switches: up 0x80, down 0x40, left 0x20, right 0x10 (gears 1 to 6, neutral)
    static const unsigned short shifts[7] = {0, 0x00A0, 0x0060, 0x0080, 0x0040, 0x0090, 0x0050};
    s->player[0] |= shifts[wmmt5_gear()];
    for (int b = 0; g_wmmt5Probe && b < 16; b++)
        if (wl_input_get(&g_wmmt5Inputs[W_PROBE + b]))
            s->player[0] |= (unsigned short)(1 << b);
    s->coins[0] = coins;
    s->analog[0] = (unsigned short)wl_input_get(&g_wmmt5Inputs[W_STEERING]);
    s->analog[1] = (unsigned short)wl_input_get(&g_wmmt5Inputs[W_GAS]);
    s->analog[2] = (unsigned short)wl_input_get(&g_wmmt5Inputs[W_BRAKE]);
}

static void hold_gear_apply(const char *value)
{
    InterlockedExchange(&g_holdGear, value && !_stricmp(value, "true"));
}

static void wangan_link_settings(void);
static void wangan_online_settings(void);

static void wmmt5_settings(void)
{
    hold_gear_apply(wl_game_option_bool("HOLD_GEAR") ? "true" : "false");
    wangan_online_settings(); // before the link: its server's address allowed
    wangan_link_settings();
}

static void wmmt5_output(const unsigned char *data, int length);
static WlJvsBoard g_jvsWmmt5 = {"COM3", "namco ltd.;NA-JV;Ver6.01;JPN,Multipurpose.", 1, 2, 2, 8, 10, 16, wmmt5_state, wmmt5_output, 1, NULL, namco_vendor};

// The steering the motor board's spring is measured against: the game's own table's
static WlInput *g_steering = &g_inputs[IN_STEERING];

// The steering motor's board on COM1 at 19200 bauds (class clWaJvIo's Pimpl, its thread +0x1f57d0).
// The board speaks in 3 characters, read 3 at a time (+0x1f5d00): "C01" its motor ready (the game
// builds its commands only then, +0x1f64e5), "C06" stopped, "E00".."E20" its errors. Once the game
// is up (+0x202ec4) it sends every 8 ms 10 bytes (+0x1f5c80, built at +0x1f6630): FF FF, a target
// position (low byte, then 6 bits) in the steering's own unit, 0x200 the middle (0x1FF seen with
// the wheel at rest), a spring's stiffness 0..127, 0,
// a damper 0..127, 0, a vibration -128..127, 0. Played here as a spring towards the target plus
// the vibration (the sign to check at the wheel).
static CRITICAL_SECTION g_motorLock;
static int g_motorReady; // "C01" given

// A command of 10 bytes, FF FF first, played; 0 for another
static int motor_command(const unsigned char *b, DWORD size)
{
    if (size < 10 || b[0] != 0xFF || b[1] != 0xFF)
    {
        static int logged;
        if (logged++ < 20)
            wl_log_hex("namco: motor board, unknown command", b, size);
        return 0;
    }
    int target = b[2] | (b[3] & 0x3F) << 8;
    int stiffness = b[4], damper = b[6], vibration = (signed char)b[8];
    double wheel = (wl_input_get(g_steering) - 32768) / 32768.0;
    wl_ffb_set_parts(0, stiffness / 127.0 * (wheel - (target - 0x200) / 512.0), 0, vibration / 128.0);
    static int last[4] = {-1, -1, -1, -1}, logged;
    if ((target != last[0] || stiffness != last[1] || damper != last[2] || vibration != last[3]) && logged++ < 200)
        wl_log("namco: motor target %04x stiffness %d damper %d vibration %d (wheel %.2f)", target, stiffness, damper, vibration, wheel);
    last[0] = target, last[1] = stiffness, last[2] = damper, last[3] = vibration;
    return 1;
}

static BOOL com1_write(const void *buffer, DWORD size, DWORD *written, LONGLONG offset)
{
    *written = size;
    motor_command((const unsigned char *)buffer, size);
    return TRUE;
}

static BOOL com1_read(void *buffer, DWORD size, DWORD *read, LONGLONG offset)
{
    *read = 0;
    EnterCriticalSection(&g_motorLock);
    if (!g_motorReady && size >= 3)
    {
        memcpy(buffer, "C01", 3);
        *read = 3;
        g_motorReady = 1;
        wl_log("namco: motor board ready (C01)");
    }
    LeaveCriticalSection(&g_motorLock);
    return TRUE;
}

static DWORD com1_modem(void)
{
    return MS_CTS_ON | MS_DSR_ON;
}

static DWORD com1_waiting(void)
{
    return g_motorReady ? 0 : 3;
}

static WlVirtualDevice g_com1 = {"COM1", NULL, com1_read, com1_write, com1_modem, com1_waiting};

// Wangan Midnight Maximum Tune 5's steering board ("STR3", class device::FFBIo) on COM1 at 115200
// bauds, a boost::asio serial port. Its answers are 3 characters (+0x723e20): "E00" ready after a
// reset (the wait after the start, +0x727020, then the motor's centre 0x1ff), "C01" the motor on,
// "C06" off, "E02".."E20" its errors. The motor's power is the JVS board's output 0x80 of the first
// byte (m_JvioGOUT's cMOTOR_BIT): cut after E00 (State_PowerOff, +0x725fe0, then C06 awaited), given
// for the game (State_PowerOn, +0x726e70, then C01 awaited); 60 s without, E2212 "STR PCB Link error".
// The motor on, the game sends Mario Kart's commands of 10 bytes (+0x726a30), each answered by "H"
// and the wheel's position on 10 bits, high byte first, 0x1ff the middle (+0x72426a): without, E20
// and E2212 again 3 s later (+0x7260d0)
static unsigned char g_strReply[64];
static int g_strReplyLength;
static int g_strMotor = -1; // the motor's power as the board last told it, -1 not yet

static void str3_answer(const char *reply)
{
    EnterCriticalSection(&g_motorLock);
    if (g_strReplyLength + 3 <= (int)sizeof g_strReply)
    {
        memcpy(g_strReply + g_strReplyLength, reply, 3);
        g_strReplyLength += 3;
    }
    LeaveCriticalSection(&g_motorLock);
}

static BOOL str3_write(const void *buffer, DWORD size, DWORD *written, LONGLONG offset)
{
    *written = size;
    if (motor_command((const unsigned char *)buffer, size))
    {
        int position = wl_input_get(g_steering) >> 6;
        char reply[3] = {'H', (char)(position >> 8), (char)position};
        str3_answer(reply);
    }
    return TRUE;
}

static BOOL str3_read(void *buffer, DWORD size, DWORD *read, LONGLONG offset)
{
    // The board speaks first, once the port is open (no command before, 60 s then E2212 "STR PCB
    // Link error")
    if (!g_motorReady)
    {
        g_motorReady = 1;
        str3_answer("E00");
    }
    EnterCriticalSection(&g_motorLock);
    DWORD n = size < (DWORD)g_strReplyLength ? size : (DWORD)g_strReplyLength;
    memcpy(buffer, g_strReply, n);
    memmove(g_strReply, g_strReply + n, g_strReplyLength - n);
    g_strReplyLength -= n;
    LeaveCriticalSection(&g_motorLock);
    *read = n;
    static int logged;
    if (n && ((const char *)buffer)[0] != 'H' && logged++ < 40)
        wl_log("namco: steering board answers %.*s", (int)n, (const char *)buffer);
    return TRUE;
}

static DWORD str3_waiting(void)
{
    return (DWORD)g_strReplyLength;
}

// The JVS outputs: the motor's power told by the board once it changes
static void wmmt5_output(const unsigned char *data, int length)
{
    jvs_output(data, length);
    int motor = length > 0 && (data[0] & 0x80);
    if (g_motorReady && motor != g_strMotor)
    {
        g_strMotor = motor;
        str3_answer(motor ? "C01" : "C06");
    }
}

static WlVirtualDevice g_str3 = {"COM1", NULL, str3_read, str3_write, com1_modem, str3_waiting};

// v1.10's card reader on COM4, 38400 bauds (v1.18's goes through bngrw.dll): an NFC reader
// speaking NXP's PN532 frames (Sony's RC-S956, Banapass's readers): 00 00 FF, the length (TFI,
// command, data) and its complement, D4 then the command and its data, their sum's complement, 00.
// Each command is acknowledged (00 00 FF 00 FF 00), then answered D5 and the command + 1. No card
// is on it: a poll (4A) finds no target, unless CARD_READER chose a real reader (nfcreader.h): the
// card on it is then the target, a MIFARE (106 kbps type A: its UID, its sector 0's blocks read back)
// or a FeliCa (212/424 kbps: its IDm and PMm).
static unsigned char g_nfcIn[300], g_nfcOut[1024];
static int g_nfcInLength, g_nfcOutLength;
static CRITICAL_SECTION g_nfcLock;

static void nfc_put(const unsigned char *b, int n)
{
    if (g_nfcOutLength + n <= (int)sizeof g_nfcOut)
    {
        memcpy(g_nfcOut + g_nfcOutLength, b, n);
        g_nfcOutLength += n;
    }
}

static void nfc_answer(int cmd, const unsigned char *data, int n)
{
    static const unsigned char ack[6] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
    nfc_put(ack, 6);
    if (n > 64 - 9)
        n = 64 - 9; // the frame's 9 bytes of its own
    unsigned char f[64] = {0x00, 0x00, 0xFF, (unsigned char)(2 + n), (unsigned char)(0x100 - (2 + n)), 0xD5, (unsigned char)(cmd + 1)};
    memcpy(f + 7, data, n);
    unsigned char sum = 0;
    for (int i = 5; i < 7 + n; i++)
        sum += f[i];
    f[7 + n] = (unsigned char)(0x100 - sum);
    f[8 + n] = 0x00;
    nfc_put(f, 9 + n);
}

static void nfc_command(const unsigned char *d, int n) // D4, the command, its data
{
    int cmd = d[1];
    static unsigned logged[256];
    if (logged[cmd]++ < 3)
        wl_log_hex("namco: card reader, command", d + 1, n - 1 < 16 ? n - 1 : 16);
    static const unsigned char firmware[4] = {0x32, 0x01, 0x06, 0x07}; // PN532 1.6
    static const unsigned char zero[64 - 9] = {0}; // as many as a frame holds
    switch (cmd)
    {
    case 0x02: // firmware version
        nfc_answer(cmd, firmware, 4);
        break;
    case 0x4A: // poll for targets: the real reader's card, else none
    {
        WlNfcCard c;
        int brty = n >= 4 ? d[3] : 0;
        if (wl_nfc_card(&c))
        {
            if (brty == 0x00 && c.type == WL_NFC_MIFARE)
            {
                unsigned char t[16] = {1, 1, 0x00, 0x04, 0x08, 4};
                memcpy(t + 6, c.uid + (c.uidLength >= 7 ? 3 : 0), 4);
                nfc_answer(cmd, t, 10);
                break;
            }
            if ((brty == 0x01 || brty == 0x02) && c.type == WL_NFC_FELICA)
            {
                static const unsigned char aic[8] = {0x00, 0xF1, 0x00, 0x00, 0x00, 0x01, 0x43, 0x00};
                unsigned char t[24] = {1, 1, 0x12, 0x01};
                memcpy(t + 4, c.idm, 8);
                int known = 0;
                for (int i = 0; i < 8; i++)
                    known |= c.pmm[i];
                memcpy(t + 12, known ? c.pmm : aic, 8);
                nfc_answer(cmd, t, 20);
                break;
            }
        }
        nfc_answer(cmd, zero, 1);
        break;
    }
    case 0x52: // release
    case 0x16: // power down
        nfc_answer(cmd, zero, 1);
        break;
    case 0x06: // registers read: their values (0s)
        nfc_answer(cmd, zero, n - 2 > 0 ? (n - 2) / 2 : 1);
        break;
    case 0x08: // registers written: a status
        nfc_answer(cmd, zero, 1);
        break;
    case 0x40: // data exchange with the real reader's MIFARE: its authentications taken, its blocks read
    {
        WlNfcCard c;
        if (n >= 4 && wl_nfc_card(&c) && c.type == WL_NFC_MIFARE)
        {
            int op = d[3];
            if (op == 0x60 || op == 0x61)
            {
                static const unsigned char ok = 0x00;
                nfc_answer(cmd, &ok, 1);
                break;
            }
            if (op == 0x30 && n >= 5)
            {
                unsigned char a[17] = {0x00};
                int block = d[4];
                if (c.blocksRead && block < 3)
                    memcpy(a + 1, c.blocks[block], 16);
                else if (block == 2)
                    memcpy(a + 1 + 6, c.access, 10);
                nfc_answer(cmd, a, 17);
                break;
            }
        }
    }
    // fall through: no target (error 01)
    case 0x42:
    {
        static const unsigned char error = 0x01;
        nfc_answer(cmd, &error, 1);
        break;
    }
    default: // 18 serial speed, 12 parameters, 14 SAM, 32 RF settings, 08 registers written...
        nfc_answer(cmd, NULL, 0);
        break;
    }
}

static BOOL com4_write(const void *buffer, DWORD size, DWORD *written, LONGLONG offset)
{
    const unsigned char *b = (const unsigned char *)buffer;
    *written = size;
    EnterCriticalSection(&g_nfcLock);
    for (DWORD i = 0; i < size; i++)
    {
        if (g_nfcInLength < (int)sizeof g_nfcIn)
            g_nfcIn[g_nfcInLength++] = b[i];
        // A frame: 00 00 FF LEN LCS data[LEN] DCS 00 (an ACK has LEN 0: the host's abort)
        unsigned char *f = g_nfcIn;
        int n = g_nfcInLength;
        while (n >= 3 && !(f[0] == 0x00 && f[1] == 0x00 && f[2] == 0xFF))
            f++, n--; // the wake-up's 55s and anything before a frame
        if (f != g_nfcIn)
        {
            memmove(g_nfcIn, f, n);
            g_nfcInLength = n;
        }
        if (n >= 5 && g_nfcIn[3] == 0 && g_nfcIn[4] == 0xFF)
        {
            g_nfcInLength = n > 6 ? n - 6 : 0; // an ACK
            memmove(g_nfcIn, g_nfcIn + 6, g_nfcInLength);
        }
        else if (n >= 5 && n >= 5 + g_nfcIn[3] + 2)
        {
            if (g_nfcIn[3] >= 2 && g_nfcIn[5] == 0xD4)
                nfc_command(g_nfcIn + 5, g_nfcIn[3]);
            int used = 5 + g_nfcIn[3] + 2;
            g_nfcInLength = n - used;
            memmove(g_nfcIn, g_nfcIn + used, g_nfcInLength);
        }
    }
    LeaveCriticalSection(&g_nfcLock);
    return TRUE;
}

static BOOL com4_read(void *buffer, DWORD size, DWORD *read, LONGLONG offset)
{
    EnterCriticalSection(&g_nfcLock);
    DWORD n = (DWORD)g_nfcOutLength < size ? (DWORD)g_nfcOutLength : size;
    memcpy(buffer, g_nfcOut, n);
    memmove(g_nfcOut, g_nfcOut + n, g_nfcOutLength - n);
    g_nfcOutLength -= n;
    LeaveCriticalSection(&g_nfcLock);
    *read = n;
    return TRUE;
}

static DWORD com4_waiting(void)
{
    return (DWORD)g_nfcOutLength;
}

static WlVirtualDevice g_com4 = {"COM4", NULL, com4_read, com4_write, com1_modem, com4_waiting};

// The Banapass card reader, through bngrw.dll (Namco's library for it, imported by the game): no
// reader on this PC. The game's boot check attaches it (+0x202d5b, +0x201426) and waits for it to
// be ready (+0x201450): the requests (attach, reset, LED, beep, URL) take the reader's number, a
// callback and its context, and the library calls back callback(number, result, context) once
// done; the game's callbacks (+0x2012c0, +0x201330) keep the result, 0 for done, -301 an error.
// BngRwIsCmdExec is 1 while a request runs. Here every request is done at once (its callback
// called right after, below); no card is ever touched (BngRwReqWaitTouch -1, as OpenParrot's
// OpenBanapass answers it).
typedef void(__cdecl *BngCallback)(int number, int result, void *context);

// The callbacks are called from a thread of the library's own, as bngrw.dll does, once the request
// has returned; never inside it. Called inside, Wangan Midnight 6 froze in its attract: its
// request (+0x8cffa6, on the game's main thread) holds a lock its callback (+0x8cf780)
// waits for, so the picture stopped for good after the reader's attach
#define BNG_QUEUE 64
static struct
{
    BngCallback callback;
    int number;
    void *context;
} g_bngDone[BNG_QUEUE];
static int g_bngHead, g_bngCount;
static SRWLOCK g_bngLock = SRWLOCK_INIT;
// Requests whose callback has not been called yet: BngRwIsCmdExec 1 until then. Wangan 6 waits
// on it after BngRwReqWaitTouch, then reads the card its callback copied (+0x64b2a7): answered 0
// at once, it read the card's buffer still empty (load_user without access code nor chip)
static volatile LONG g_bngPending;
static CONDITION_VARIABLE g_bngWake = CONDITION_VARIABLE_INIT;

static DWORD WINAPI bng_thread(LPVOID)
{
    for (;;)
    {
        AcquireSRWLockExclusive(&g_bngLock);
        while (!g_bngCount)
            SleepConditionVariableSRW(&g_bngWake, &g_bngLock, INFINITE, 0);
        BngCallback callback = g_bngDone[g_bngHead].callback;
        int number = g_bngDone[g_bngHead].number;
        void *context = g_bngDone[g_bngHead].context;
        g_bngHead = (g_bngHead + 1) % BNG_QUEUE;
        g_bngCount--;
        ReleaseSRWLockExclusive(&g_bngLock);
        callback(number, 0, context);
        InterlockedDecrement(&g_bngPending);
    }
}

static BOOL CALLBACK bng_start(PINIT_ONCE, PVOID, PVOID *)
{
    HANDLE t = CreateThread(NULL, 0, bng_thread, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
    else
        wl_log("namco: the card reader's thread cannot start: its callbacks are called at once");
    return t != NULL;
}

// The request done (result 0): its callback queued for the library's thread
static void bng_done(UINT number, BngCallback callback, void *context)
{
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    if (!callback)
        return;
    int queued = 0;
    if (InitOnceExecuteOnce(&once, bng_start, NULL, NULL))
    {
        AcquireSRWLockExclusive(&g_bngLock);
        if (g_bngCount < BNG_QUEUE)
        {
            int i = (g_bngHead + g_bngCount++) % BNG_QUEUE;
            g_bngDone[i].callback = callback;
            g_bngDone[i].number = (int)number;
            g_bngDone[i].context = context;
            queued = 1;
            InterlockedIncrement(&g_bngPending);
        }
        ReleaseSRWLockExclusive(&g_bngLock);
        WakeConditionVariable(&g_bngWake);
    }
    if (!queued)
    {
        static int told;
        if (!told++)
            wl_log("namco: the card reader's callbacks: queue full, one called at once");
        callback((int)number, 0, context);
    }
}

static int WINAPI bng_init(void)
{
    wl_log("namco: BngRwInit (the card reader, emulated: no card)");
    return 0;
}

static int WINAPI bng_attach(UINT number, char *port, int a, int b, BngCallback callback, void *context)
{
    wl_log("namco: BngRwAttach %u \"%s\": attached", number, port ? port : "");
    bng_done(number, callback, context);
    return 1;
}

static int WINAPI bng_is_cmd_exec(UINT number)
{
    return g_bngPending > 0 ? 1 : 0;
}

// A Banapass card held to the reader: Insert / P1_Card ([Game.mkdx] BANAPASS_ACCESS_CODE and
// BANAPASS_CHIP_ID). The game asks again and again (BngRwReqWaitTouch, -1: no card); a press of the
// key answers once: 1, and the library's callback(number, 0, card, context) from its thread with the
// card's 168 bytes. Their layout and the template's constant bytes are OpenParrot's OpenBanapass
// (banapass.cpp, GPL v3): the chip ID as hex text at 0x2c, the access code as 20 digits at 0x50
typedef void(__cdecl *BngTouchCallback)(int number, int result, void *card, void *context);

static const unsigned char g_bngCardTemplate[168] = { // OpenParrot OpenBanapass (GPL v3)
    0x01, 0x01, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x92, 0x2E, 0x58, 0x32, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7F, 0x5C, 0x97, 0x44, 0xF0, 0x88, 0x04, 0x00, 0x43, 0x26, 0x2C, 0x33, 0x00, 0x04,
    0x06, 0x10, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30,
    0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x00, 0x00, 0x00, 0x00, 0x30, 0x30,
    0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30,
    0x30, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x4E, 0x42, 0x47, 0x49, 0x43, 0x36, 0x00, 0x00, 0xFA, 0xE9, 0x69, 0x00, 0xF6, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

static unsigned char g_bngCard[169];

struct BngTouch
{
    BngTouchCallback callback;
    int number;
    void *context;
};

static DWORD WINAPI bng_touch_thread(LPVOID p)
{
    BngTouch t = *(BngTouch *)p;
    delete (BngTouch *)p;
    t.callback(t.number, 0, g_bngCard, t.context);
    InterlockedDecrement(&g_bngPending);
    return 0;
}

static int WINAPI bng_wait_touch(UINT number, int a, UINT b, void *callback, void *context)
{
    static int held;
    static LONG asked;
    if (!InterlockedExchange(&asked, 1))
        wl_log("namco: BngRwReqWaitTouch: the game waits for a card (reader %u)", number);
    char access[64] = "", chip[64] = "";
    if (wl_nfc_mode() != WL_NFC_EMULATED)
    {
        // A real card put on the PC's reader (CARD_READER, nfcreader.h): touched once each time it is
        // put on; its access code (a Banapass's or an Aime's block 2, else made of its ID) and its ID
        static unsigned last;
        WlNfcCard c;
        if (!wl_nfc_card(&c) || c.serial == last || !callback)
            return -1;
        last = c.serial;
        wl_nfc_access_digits(&c, access);
        wl_nfc_chip_hex(&c, chip);
    }
    else
    {
        // The game's own card input: Mario Kart's table, or Wangan 6's (it was Mario Kart's for both:
        // Wangan 6's card never touched)
        int now = g_cardInput && wl_input_get(g_cardInput) != 0;
        int press = now && !held;
        held = now;
        if (!press || !callback)
            return -1; // no card
        wl_game_option("BANAPASS_ACCESS_CODE", access, sizeof access);
        wl_game_option("BANAPASS_CHIP_ID", chip, sizeof chip);
    }
    if (strlen(access) != 20 || strspn(access, "0123456789") != 20)
    {
        // No card number set (BANAPASS_ACCESS_CODE): no card touched, the game plays without one
        static LONG told;
        if (!InterlockedExchange(&told, 1))
            wl_log("namco: no Banapass card number set (BANAPASS_ACCESS_CODE, 20 digits): no card touched");
        return -1;
    }
    if (strlen(chip) != 32 || strspn(chip, "0123456789abcdefABCDEF") != 32)
    {
        // No chip ID set: one made from the access code, the same card each time (32 hex digits)
        char made[48];
        snprintf(made, sizeof made, "%s000000000000", access);
        snprintf(chip, sizeof chip, "%.32s", made);
    }
    memcpy(g_bngCard, g_bngCardTemplate, sizeof g_bngCardTemplate);
    memcpy(g_bngCard + 0x2C, chip, 33);
    memcpy(g_bngCard + 0x50, access, 21);
    wl_log("namco: Banapass card touched (access code %s, chip %s)", access, chip);
    BngTouch *t = new BngTouch{(BngTouchCallback)callback, (int)number, context};
    InterlockedIncrement(&g_bngPending);
    HANDLE h = CreateThread(NULL, 0, bng_touch_thread, t, 0, NULL);
    if (h)
        CloseHandle(h);
    else
        bng_touch_thread(t);
    return 1;
}

static int WINAPI bng_cancel(UINT number)
{
    return number > 7 ? -100 : 1;
}

static int WINAPI bng_set_led_power(UINT a, UINT b, UINT c)
{
    return 0;
}

static int WINAPI bng_dev_reset(UINT number, BngCallback callback, void *context)
{
    bng_done(number, callback, context);
    return 1;
}

static int WINAPI bng_request(UINT number, UINT value, BngCallback callback, void *context) // LED, beep
{
    bng_done(number, callback, context);
    return 1;
}

static int WINAPI bng_send_url(UINT number, int a, UINT b, int *c, char *d, char *e, BngCallback callback, void *context)
{
    if (number > 7 || !d)
        return -100;
    bng_done(number, callback, context);
    return 1;
}

static void WINAPI bng_fin(void)
{
}

// Wangan Midnight 6's (64 bits) two more: the library's version, an action (as LED and beep)
static unsigned int WINAPI bng_get_version(void)
{
    return 0x1000000;
}

static int WINAPI bng_action(UINT number, UINT action, BngCallback callback, void *context)
{
    bng_done(number, callback, context);
    return 1;
}

// Mario Kart DX 1.18 (32 bits) imports them decorated (__stdcall), Wangan 6 (64 bits) by their names
#ifdef _WIN64
#define BNG(name, bytes) #name
#else
#define BNG(name, bytes) "_" #name "@" #bytes
#endif

static void bngrw_patch(void)
{
    static const struct
    {
        const char *name;
        void *fn;
    } fns[] = {{BNG(BngRwInit, 0), (void *)bng_init},
               {BNG(BngRwAttach, 24), (void *)bng_attach},
               {BNG(BngRwIsCmdExec, 4), (void *)bng_is_cmd_exec},
               {BNG(BngRwReqWaitTouch, 20), (void *)bng_wait_touch},
               {BNG(BngRwReqCancel, 4), (void *)bng_cancel},
               {BNG(BngRwSetLedPower, 12), (void *)bng_set_led_power},
               {BNG(BngRwDevReset, 12), (void *)bng_dev_reset},
               {BNG(BngRwReqLed, 16), (void *)bng_request},
               {BNG(BngRwReqBeep, 16), (void *)bng_request},
               {BNG(BngRwReqSendUrlTo, 32), (void *)bng_send_url},
               {BNG(BngRwFin, 0), (void *)bng_fin},
               {BNG(BngRwGetVersion, 0), (void *)bng_get_version},
               {BNG(BngRwReqAction, 16), (void *)bng_action}};
    int n = 0;
    for (int i = 0; i < (int)(sizeof fns / sizeof fns[0]); i++)
    {
        void *was;
        n += wl_patch_iat(GetModuleHandleW(NULL), "bngrw.dll", fns[i].name, fns[i].fn, &was) != 0;
    }
    wl_log("namco: %d of bngrw.dll's functions (the card reader) given by windowsloader", n);
}

// The cabinet's security key, a USB device of its own (interface {3ABF6F2D-71C4-462a-8A92-
// 1E6861E6AF27}, its driver's DeviceIoControl 0x220408 and 0x220410, signed data): +0x4b17b0 finds
// it, reads it and checks it, then fills the cabinet's information (0x628 bytes) the boot check's
// "drive cabinet" step reads (+0x207c50): at +0x428 the key's 12 digits, "2710" the game, a digit,
// a digit of 0..3, 4 or 9, "02", 4 digits. Answered as a present and verified key, as linuxloader
// answers its games' keys: the information filled with such a number, nothing else. Its last digit
// is the cabinet's number in the link (below), each cabinet its own key.
static int g_cabinet = 1; // the cabinet's number in the link, 1..4

static int __cdecl cabinet_key(void *info)
{
    memset(info, 0, 0x628);
    wchar_t id[13];
    swprintf(id, 13, L"27101102000%d", g_cabinet);
    wcscpy_s((wchar_t *)((char *)info + 0x428), 13, id);
    static int logged;
    if (!logged++)
        wl_log("namco: the cabinet's security key, emulated: present, verified (%S)", id);
    return 1;
}

// The cabinets' network: the boot check's link step (+0x31cb20) wants the cabinet's address in
// 192.168.112.11..20 (errors 0x11, 0x13 otherwise) and a gateway (error 0x10); the address is the
// last interface in 192.168. that WSAIoctl(SIO_GET_INTERFACE_LIST) gives (+0x31c3c0), the gateway
// GetAdaptersInfo's. The game's own calls (its imports) see one interface, cabinet N's
// 192.168.112.(10 + N) behind 192.168.112.1; the PC's network is left as it is (the game's attempts
// to change it, ipconfig and routes, are refused by system.cpp).
#define CABINET_NET 0x0070A8C0u  // 192.168.112.0, in network order
#define CABINET_MASK 0x00FFFFFFu // 255.255.255.0

static ULONG cabinet_address(int n)
{
    return CABINET_NET | (ULONG)(10 + n) << 24;
}

struct WlInterfaceInfo // INTERFACE_INFO, 76 bytes
{
    ULONG flags; // IFF_UP 1, IFF_BROADCAST 2, IFF_LOOPBACK 4
    struct
    {
        USHORT family, port;
        ULONG address;
        unsigned char rest[16];
    } address, broadcast, mask;
};

struct WlIpAddrString // IP_ADDR_STRING
{
    WlIpAddrString *next;
    char address[16], mask[16];
    DWORD context;
};

struct WlAdapterInfo // IP_ADAPTER_INFO
{
    WlAdapterInfo *next;
    DWORD comboIndex;
    char name[260], description[132];
    UINT addressLength;
    BYTE mac[8];
    DWORD index;
    UINT type, dhcpEnabled;
    WlIpAddrString *current;
    WlIpAddrString ipAddressList, gatewayList, dhcpServer;
    BOOL haveWins;
    WlIpAddrString primaryWins, secondaryWins;
    __int64 leaseObtained, leaseExpires;
};

static int(WINAPI *oWSAIoctl)(UINT_PTR, DWORD, void *, DWORD, void *, DWORD, DWORD *, void *, void *);
static int WINAPI cabinet_WSAIoctl(UINT_PTR s, DWORD code, void *in, DWORD inSize, void *out, DWORD outSize, DWORD *returned, void *ov, void *cr)
{
    if (code != 0x4004747F || !out || outSize < sizeof(WlInterfaceInfo)) // SIO_GET_INTERFACE_LIST
        return oWSAIoctl(s, code, in, inSize, out, outSize, returned, ov, cr);
    memset(out, 0, outSize); // the game counts its entries wrongly (bytes / 24): the others read as down
    WlInterfaceInfo *i = (WlInterfaceInfo *)out;
    i->flags = 1 | 2;
    i->address.family = i->broadcast.family = i->mask.family = 2; // AF_INET
    i->address.address = cabinet_address(g_cabinet);
    i->broadcast.address = 0xFFFFFFFFu;
    i->mask.address = CABINET_MASK;
    if (returned)
        *returned = sizeof(WlInterfaceInfo);
    static int logged;
    if (!logged++)
        wl_log("namco: the cabinet's network interface given to the game: 192.168.112.%d/24", 10 + g_cabinet);
    return 0;
}

static ULONG WINAPI cabinet_GetAdaptersInfo(void *info, ULONG *size)
{
    if (!size)
        return ERROR_INVALID_PARAMETER;
    if (!info || *size < sizeof(WlAdapterInfo))
    {
        *size = sizeof(WlAdapterInfo);
        return ERROR_BUFFER_OVERFLOW;
    }
    WlAdapterInfo *a = (WlAdapterInfo *)info;
    memset(a, 0, sizeof *a);
    strcpy_s(a->name, sizeof a->name, "{00000000-0000-0000-0000-000000000011}");
    strcpy_s(a->description, sizeof a->description, "Cabinet network (windowsloader)");
    const BYTE mac[6] = {0x00, 0xD0, 0xF1, 0x01, 0x02, (BYTE)(0x10 + g_cabinet)};
    a->addressLength = 6;
    memcpy(a->mac, mac, 6);
    a->index = 11;
    a->type = 6; // MIB_IF_TYPE_ETHERNET
    snprintf(a->ipAddressList.address, 16, "192.168.112.%d", 10 + g_cabinet);
    strcpy_s(a->ipAddressList.mask, 16, "255.255.255.0");
    strcpy_s(a->gatewayList.address, 16, "192.168.112.1");
    strcpy_s(a->gatewayList.mask, 16, "255.255.255.255");
    *size = sizeof *a;
    return 0;
}

// The game then makes the cabinets' gateway the PC's default route (+0x31c180: each default route
// deleted, one set again) and stops on error 0x10 when that fails: its two calls are taken as
// done, nothing is changed
static DWORD WINAPI cabinet_route(void *row)
{
    static int logged;
    if (!logged++)
        wl_log("namco: the game's change of the default route (the cabinets' gateway) taken as done, the PC's routes left alone");
    return 0;
}

// And pings the cabinets' router, 192.168.112.254 (+0x31c9c0, 4 tries of 100 ms), wanting its data
// back: the router, the cabinet itself and the other cabinets of the link answer; any other address
// is a time-out, nothing is sent
#define CABINET_ROUTER 0xFE70A8C0u // 192.168.112.254, in network order

#define LINK_MAX 4
static int g_linkCount;                // the cabinets of the link, 0: alone
static int g_mkdxPcbHeld;              // 1.18 linked: its PCB-ID kept at CABINET (mkdx_pcb_hold)
static ULONG g_linkAddress[LINK_MAX]; // their real addresses, cabinet 1's first, network order

struct WlEchoReply // ICMP_ECHO_REPLY
{
    ULONG address, status, roundTrip;
    USHORT dataSize, reserved;
    void *data;
    struct
    {
        UCHAR ttl, tos, flags, optionsSize;
        UCHAR *options;
    } options;
};

static DWORD WINAPI cabinet_IcmpSendEcho(HANDLE icmp, ULONG to, void *data, WORD size, void *options, void *reply, DWORD replySize, DWORD timeout)
{
    static int logged;
    int cabinet = (to & CABINET_MASK) == CABINET_NET ? (int)(to >> 24) - 10 : 0;
    // Outside the cabinets' network (v1.18's ALL.Net check traceroutes 10.69.69.254, 10 hops of 4 s
    // timed out: 45 s of its boot check): answered at once from the address asked, the route's end
    int outside = (to & CABINET_MASK) != CABINET_NET;
    int known = outside || to == CABINET_ROUTER || cabinet == g_cabinet || (cabinet >= 1 && cabinet <= g_linkCount);
    if (!known || !reply || replySize < sizeof(WlEchoReply) + size) // the game gives no more
    {
        if (logged++ < 10)
            wl_log("namco: ping %lu.%lu.%lu.%lu: no answer (the cabinets' network is the router and this cabinet)", to & 0xFF, to >> 8 & 0xFF,
                   to >> 16 & 0xFF, to >> 24);
        Sleep(timeout < 1000 ? timeout : 1000);
        SetLastError(11010); // IP_REQ_TIMED_OUT
        return 0;
    }
    WlEchoReply *r = (WlEchoReply *)reply;
    memset(r, 0, sizeof *r);
    r->address = to;
    r->roundTrip = 1;
    r->dataSize = size;
    r->data = r + 1;
    r->options.ttl = 128;
    if (size)
        memcpy(r + 1, data, size);
    if (logged++ < 10)
        wl_log("namco: ping %lu.%lu.%lu.%lu answered", to & 0xFF, to >> 8 & 0xFF, to >> 16 & 0xFF, to >> 24);
    return 1;
}

// The network authentication: without its server, the game plays offline only while its last
// authentication (F:/system/last_auth.bin, 56 bytes, "ABGN") is recent enough, +0x62e60, asked at
// 13 places; error 0x39 at boot otherwise. The servers of these cabinets are gone: answered as a
// recent authentication, as the key above
static int WINAPI cabinet_auth_recent(void *auth)
{
    static int logged;
    if (!logged++)
        wl_log("namco: the network authentication taken as recent (offline play allowed)");
    return 1;
}

// Offline, the game also stops 36 hours (129600 s) after it went offline, a date kept in
// F:/system/boot_limit.bin (+0x68430, "オフライン状態開始から規定時間経過したため、起動制限が発生", error
// 0x37): taken as not reached. Its object comes in eax and nothing on the stack: a function
// without arguments answers.
static int __cdecl cabinet_offline_limit(void)
{
    static int logged;
    if (!logged++)
        wl_log("namco: the offline time limit taken as not reached");
    return 0;
}

// The link, up to 4 cabinets on UDP 20199 (+0x318c40, its sockets' only sendto and recvfrom): each
// cabinet broadcasts "MK3" 0x12 0x10, its mode, its group and its PCB-ID - 1, about every 10 s
// (+0x319280); one heard from the cabinets' network (the sender's address) is a cabinet of the link,
// its packets sent to that address on UDP 20100 + its group. The PCB-ID (1..4) is the game's own
// setting, in its test menu: two cabinets with the same, error E24-03 "PCB ID already in use" (as on
// the cabinets). Its number for windowsloader is [Game.mkdx] CABINET, its address 192.168.112.(10 +
// N); LINK lists the cabinets' real addresses (cabinet 1's first), the game's packets carried
// between them:
//   bind 0.0.0.0 or its own address       -> its real address, the same port
//   bind another cabinet's address        -> refused, as on the cabinet (not its address)
//   sendto 255.255.255.255, 192.168.112.255 -> each cabinet's real address, its own too
//   sendto 192.168.112.(10 + N)           -> cabinet N's real address; the other .112 dropped
//   recvfrom cabinet N's real address     -> from 192.168.112.(10 + N); any other not heard
// Without LINK the cabinet is alone, as before: its broadcast heard from 127.0.0.1 (system.cpp).
// A link on one PC (a test): LINK = 127.0.0.1,127.0.0.2, each game its CABINET.
static int(WSAAPI *olink_bind)(SOCKET, const sockaddr *, int);
static int(WSAAPI *olink_sendto)(SOCKET, const char *, int, int, const sockaddr *, int);
static int(WSAAPI *olink_recvfrom)(SOCKET, char *, int, int, sockaddr *, int *);

// A function of ws2_32's, imported by its number (the game's) or by its name
static int patch_ws2(HMODULE exe, int ordinal, const char *name, void *fn, void **original)
{
    return wl_patch_iat(exe, "WS2_32.dll", (const char *)(ULONG_PTR)ordinal, fn, original) || wl_patch_iat(exe, "WS2_32.dll", name, fn, original);
}

static void link_log(const char *what, const sockaddr_in *a, const sockaddr_in *to, int r, DWORD err, const char *data = NULL)
{
    static volatile LONG logged;
    if (InterlockedIncrement(&logged) > 200)
        return;
    const unsigned char *b = (const unsigned char *)&a->sin_addr, *c = (const unsigned char *)&to->sin_addr;
    char hex[3 * 8 + 1] = "";
    for (int i = 0; data && i < r && i < 8; i++)
        snprintf(hex + 3 * i, sizeof hex - 3 * i, "%02x ", (unsigned char)data[i]);
    wl_log("namco: link %s %u.%u.%u.%u:%u -> %u.%u.%u.%u: %d (%lu) %s", what, b[0], b[1], b[2], b[3], ntohs(a->sin_port), c[0], c[1], c[2],
           c[3], r, r < 0 ? err : 0, hex);
}

static int WSAAPI link_bind(SOCKET s, const sockaddr *a, int len)
{
    if (!g_linkCount || !a || len < (int)sizeof(sockaddr_in) || a->sa_family != AF_INET)
        return olink_bind(s, a, len);
    sockaddr_in to;
    memcpy(&to, a, sizeof to);
    ULONG ip = to.sin_addr.s_addr;
    if (ip != INADDR_ANY && ip != cabinet_address(g_cabinet))
    {
        if ((ip & CABINET_MASK) != CABINET_NET)
            return olink_bind(s, a, len);
        link_log("bind refused", &to, &to, -1, WSAEADDRNOTAVAIL);
        WSASetLastError(WSAEADDRNOTAVAIL);
        return SOCKET_ERROR;
    }
    to.sin_addr.s_addr = g_linkAddress[g_cabinet - 1];
    wl_busy_enter(); // the cabinet's real address: not refused by system.cpp
    int r = olink_bind(s, (const sockaddr *)&to, sizeof to);
    DWORD err = WSAGetLastError();
    wl_busy_leave();
    link_log("bind", (const sockaddr_in *)a, &to, r, err);
    WSASetLastError(err);
    return r;
}

static int WSAAPI link_sendto(SOCKET s, const char *buf, int n, int flags, const sockaddr *a, int len)
{
    if (!g_linkCount || !a || len < (int)sizeof(sockaddr_in) || a->sa_family != AF_INET)
        return olink_sendto(s, buf, n, flags, a, len);
    sockaddr_in to;
    memcpy(&to, a, sizeof to);
    ULONG ip = to.sin_addr.s_addr;
    int first, last;
    if (ip == INADDR_BROADCAST || ip == (CABINET_NET | ~CABINET_MASK))
        first = 0, last = g_linkCount - 1;
    else if ((ip & CABINET_MASK) == CABINET_NET)
    {
        int cabinet = (int)(ip >> 24) - 10;
        if (cabinet < 1 || cabinet > g_linkCount)
            return n; // no such cabinet
        first = last = cabinet - 1;
    }
    else
        return olink_sendto(s, buf, n, flags, a, len);
    // 1.18's announcement ("MK3" 0x12 0x10, mode, group, PCB-ID - 1): its PCB-ID the link's number
    // from the first one, before mkdx_pcb_keeper's first look at the new object
    char announce[8];
    if (g_mkdxPcbHeld && n == 8 && !memcmp(buf, "MK3\x12\x10", 5) && (unsigned char)buf[7] != (unsigned char)(g_cabinet - 1))
    {
        memcpy(announce, buf, 8);
        announce[7] = (char)(g_cabinet - 1);
        buf = announce;
    }
    wl_busy_enter();
    // Sent from the cabinet's real address (a socket not bound yet is bound to it): a link on one
    // PC tells its games apart by it
    sockaddr_in self;
    int selfLen = sizeof self;
    if (getsockname(s, (sockaddr *)&self, &selfLen) && WSAGetLastError() == WSAEINVAL)
    {
        memset(&self, 0, sizeof self);
        self.sin_family = AF_INET;
        self.sin_addr.s_addr = g_linkAddress[g_cabinet - 1];
        bind(s, (const sockaddr *)&self, sizeof self);
    }
    int r = n;
    DWORD err = 0;
    for (int i = first; i <= last; i++)
    {
        to.sin_addr.s_addr = g_linkAddress[i];
        if (!to.sin_addr.s_addr)
            continue; // LINK = AUTO: that cabinet not started
        int sent = olink_sendto(s, buf, n, flags, (const sockaddr *)&to, sizeof to);
        if (sent < 0 && first == last)
            r = sent, err = WSAGetLastError();
        static volatile LONG logged[LINK_MAX];
        if (InterlockedIncrement(&logged[i]) <= 20)
            link_log("sendto", (const sockaddr_in *)a, &to, sent, WSAGetLastError(), buf);
    }
    wl_busy_leave();
    WSASetLastError(err);
    return r;
}

static int WSAAPI link_recvfrom(SOCKET s, char *buf, int n, int flags, sockaddr *from, int *fromLen)
{
    int r = olink_recvfrom(s, buf, n, flags, from, fromLen);
    if (!g_linkCount || r < 0 || !from || !fromLen || *fromLen < (int)sizeof(sockaddr_in) || from->sa_family != AF_INET)
        return r;
    sockaddr_in *f = (sockaddr_in *)from;
    for (int i = 0; i < g_linkCount; i++)
        if (f->sin_addr.s_addr == g_linkAddress[i])
        {
            sockaddr_in real = *f;
            f->sin_addr.s_addr = cabinet_address(i + 1);
            static volatile LONG logged[LINK_MAX];
            if (InterlockedIncrement(&logged[i]) <= 20)
                link_log("recvfrom", &real, f, r, 0, buf);
            return r;
        }
    static volatile LONG logged;
    if (InterlockedIncrement(&logged) <= 10)
        link_log("recvfrom, not a cabinet's: not heard", f, f, r, 0);
    WSASetLastError(WSAEWOULDBLOCK);
    return SOCKET_ERROR;
}

// A link on one PC: the game runs once per PC (its mutex "MKAGP3", +0x36f000); each cabinet's game
// has its own then
static int link_on_this_pc(void)
{
    return g_linkCount && (g_linkAddress[g_cabinet - 1] & 0xFF) == 127;
}

static HANDLE(WINAPI *olink_CreateMutexA)(LPSECURITY_ATTRIBUTES, BOOL, LPCSTR);
static HANDLE WINAPI link_CreateMutexA(LPSECURITY_ATTRIBUTES sa, BOOL owner, LPCSTR name)
{
    if (!link_on_this_pc() || !name || strcmp(name, "MKAGP3"))
        return olink_CreateMutexA(sa, owner, name);
    char own[16];
    snprintf(own, sizeof own, "MKAGP3-%d", g_cabinet);
    wl_log("namco: link on this PC: the game's mutex %s", own);
    return olink_CreateMutexA(sa, owner, own);
}

static HANDLE(WINAPI *olink_CreateMutexW)(LPSECURITY_ATTRIBUTES, BOOL, LPCWSTR);
static HANDLE WINAPI link_CreateMutexW(LPSECURITY_ATTRIBUTES sa, BOOL owner, LPCWSTR name)
{
    if (!link_on_this_pc() || !name || wcscmp(name, L"MKAGP3"))
        return olink_CreateMutexW(sa, owner, name);
    wchar_t own[16];
    swprintf(own, 16, L"MKAGP3-%d", g_cabinet);
    wl_log("namco: link on this PC: the game's mutex %S", own);
    return olink_CreateMutexW(sa, owner, own);
}

// v1.05 and v1.06's settings (F:\TestMode\testmode_<n>.bin and its copy in G:\, 168 bytes): a
// CRC-16 (ARC: 0x8005 reflected, from 0) of bytes 2..165 first, its complement in the last two.
// GAME OPTIONS' NAMCAM and STEERING WHEEL REACTION are its bytes 0x1d and 0x1e, 1 ON: copies
// without them show "The camera is currently unavailable" and send the motor board nothing. Turned
// ON as the game reads the file (CAMERA_WHEEL_ON), the file left as it is
static int g_cameraWheelOn;

static unsigned short crc16_arc(const unsigned char *p, size_t n)
{
    unsigned c = 0;
    while (n--)
    {
        c ^= *p++;
        for (int i = 0; i < 8; i++)
            c = c & 1 ? c >> 1 ^ 0xA001 : c >> 1;
    }
    return (unsigned short)c;
}

static void mkdx_settings_read(unsigned char *d, DWORD size, unsigned long long offset)
{
    if (!g_cameraWheelOn || offset || size != 168)
        return;
    unsigned short crc = crc16_arc(d + 2, 164);
    if ((d[0] | d[1] << 8) != crc || (d[166] | d[167] << 8) != (unsigned short)~crc || d[0x1D] > 1 || d[0x1E] > 1)
    {
        wl_log("namco: the game's settings (testmode_*.bin) not in the form known: NAMCAM and STEERING WHEEL REACTION left as they are");
        return;
    }
    if (d[0x1D] && d[0x1E])
    {
        wl_log("namco: the game's settings read with NAMCAM and STEERING WHEEL REACTION already ON");
        return;
    }
    wl_log("namco: the game's settings read with NAMCAM %s and STEERING WHEEL REACTION %s: both given ON (the file left as it is)",
           d[0x1D] ? "ON" : "OFF", d[0x1E] ? "ON" : "OFF");
    d[0x1D] = d[0x1E] = 1;
    crc = crc16_arc(d + 2, 164);
    d[0] = (unsigned char)crc, d[1] = (unsigned char)(crc >> 8);
    d[166] = (unsigned char)~crc, d[167] = (unsigned char)(~crc >> 8);
}

// 1.18's PCB-ID kept at the link's number: cloned cabinets have the same testmode_*.bin, so the same
// PCB-ID, and E24-03. The link's object (made at +0x316c97, its pointer at +0xac373c) holds the
// PCB-ID - 1 at +0xc (the inner object's +8, set by its constructor +0x318c40 from edx), the byte its
// announcements carry (+0x319372) and the one it compares the others' with
static unsigned char *g_mkdxExe; // 1.18's base, 0 for the other versions

// The rest of the game has its own: the test menu's (its settings' +0x70, [[[+0xac2a08]+0x190]+0x34]),
// copied to +0x67af18 when linked (+0x31bc60, +0x31b25b; -1 alone), read by the selection screens and
// the race's: kept too, or the second cabinet takes itself for the first there, waits for no one
// and the first waits for it ("Waiting for other players") until its time is out
static int mkdx_pcb_fix(volatile unsigned *id, unsigned want, const char *what, int *said)
{
    if (*id == want)
        return 0;
    if ((*said)++ < 9)
        wl_log("namco: link: the PCB-ID (%s) was %d: %u (the link's number)", what, (int)*id + 1, want + 1);
    *id = want;
    return 1;
}

static DWORD WINAPI mkdx_pcb_keeper(void *)
{
    volatile ULONG_PTR *object = (volatile ULONG_PTR *)(g_mkdxExe + 0xac373c);
    volatile ULONG_PTR *settings = (volatile ULONG_PTR *)(g_mkdxExe + 0xac2a08);
    volatile unsigned *index = (volatile unsigned *)(g_mkdxExe + 0x67af18);
    unsigned want = (unsigned)(g_cabinet - 1);
    int saidObject = 0, saidSettings = 0, saidIndex = 0;
    for (;; Sleep(20))
    {
        ULONG_PTR s = *settings;
        if (s && (s = *(volatile ULONG_PTR *)(s + 0x190)) != 0 && (s = *(volatile ULONG_PTR *)(s + 0x34)) != 0)
            mkdx_pcb_fix((volatile unsigned *)(s + 0x70), want, "test menu", &saidSettings);
        if (*index != 0xFFFFFFFFu)
            mkdx_pcb_fix(index, want, "game", &saidIndex);
        ULONG_PTR p = *object;
        if (p)
            mkdx_pcb_fix((volatile unsigned *)(p + 0xc), want, "link", &saidObject);
    }
}

static void mkdx_pcb_hold(void)
{
    // call +0x318880 (the link's object made), then mov [+0xac373c], eax
    unsigned char *at = g_mkdxExe + 0x316c97;
    unsigned global = (unsigned)(ULONG_PTR)(g_mkdxExe + 0xac373c);
    if (at[0] != 0xE8 || at + 5 + *(int *)(at + 1) != g_mkdxExe + 0x318880 || at[9] != 0xA3 || *(unsigned *)(at + 10) != global)
    {
        wl_log("namco: link: unexpected code where the link's object is made: the PCB-ID stays the test menu's");
        return;
    }
    g_mkdxPcbHeld = 1;
    CloseHandle(CreateThread(NULL, 0, mkdx_pcb_keeper, NULL, 0, NULL));
    wl_log("namco: link: PCB-ID kept at %d (the link's number)", g_cabinet);
}

// LINK = AUTO: a cabinet started later is added to the addresses while the game runs
static DWORD WINAPI mkdx_auto_follow(void *)
{
    for (;; Sleep(500))
        for (int k = 1; k <= g_linkCount; k++)
        {
            ULONG ip = wl_link_ip(k);
            if (ip && ip != g_linkAddress[k - 1])
                InterlockedExchange((volatile LONG *)&g_linkAddress[k - 1], (LONG)ip);
        }
}

// The link's settings: LINK's addresses, CABINET the cabinet's number (0: the first of LINK's
// addresses that is this PC's); LINK = AUTO: found on the network, the first started cabinet 1
static void mkdx_settings(void)
{
    // The players' photos (Media Foundation): the PC's camera, or an emulated one
    wl_camera_settings();
    g_cameraWheelOn = wl_game_option_bool("CAMERA_WHEEL_ON");
    char list[256];
    wl_game_option("LINK", list, sizeof list);
    g_cabinet = wl_game_option_int("CABINET");
    char *word = list + strspn(list, " \t");
    word[strcspn(word, " \t\r\n;")] = 0;
    if (!_stricmp(word, "AUTO"))
    {
        // The cabinets found on the network (link.cpp), their addresses followed while the game runs
        list[0] = 0;
        int count = wl_link_auto_only();
        if (count > LINK_MAX)
            count = LINK_MAX;
        if (count)
        {
            g_cabinet = wl_link_cabinet();
            for (int k = 1; k <= count; k++)
                g_linkAddress[k - 1] = wl_link_ip(k);
            g_linkCount = count;
            CloseHandle(CreateThread(NULL, 0, mkdx_auto_follow, NULL, 0, NULL));
        }
        else
            g_cabinet = 1;
    }
    else if (!_stricmp(word, "OFF") || !_stricmp(word, "SOLO"))
        list[0] = 0;
    for (char *p = strtok(list, ",; "); p && g_linkCount < LINK_MAX; p = strtok(NULL, ",; "))
    {
        unsigned b[4];
        char end;
        if (sscanf_s(p, "%u.%u.%u.%u%c", &b[0], &b[1], &b[2], &b[3], &end, 1) != 4 || b[0] > 255 || b[1] > 255 || b[2] > 255 || b[3] > 255 ||
            !b[0])
            wl_log("namco: link: \"%s\" is not an address, left out", p);
        else
            g_linkAddress[g_linkCount++] = b[0] | b[1] << 8 | b[2] << 16 | b[3] << 24;
    }
    if (g_linkCount && g_cabinet < 1)
    {
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
        wl_busy_enter();
        for (int i = 0; i < g_linkCount && g_cabinet < 1; i++)
        {
            SOCKET t = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            sockaddr_in a = {};
            a.sin_family = AF_INET;
            a.sin_addr.s_addr = g_linkAddress[i];
            if (t != INVALID_SOCKET && !bind(t, (const sockaddr *)&a, sizeof a))
                g_cabinet = i + 1;
            closesocket(t);
        }
        wl_busy_leave();
        WSACleanup();
        if (g_cabinet < 1)
        {
            wl_log("namco: link: none of LINK's addresses is this PC's (CABINET not set): the cabinet stays alone");
            g_linkCount = 0;
        }
    }
    if (g_cabinet < 1 || g_cabinet > LINK_MAX || (g_linkCount && g_cabinet > g_linkCount))
    {
        if (g_linkCount)
            wl_log("namco: link: CABINET %d is not one of LINK's %d addresses: the cabinet stays alone", g_cabinet, g_linkCount);
        g_cabinet = g_cabinet >= 1 && g_cabinet <= LINK_MAX ? g_cabinet : 1;
        g_linkCount = 0;
    }
    if (g_linkCount)
    {
        ULONG ip = g_linkAddress[g_cabinet - 1];
        wl_log("namco: link: cabinet %d of %d (192.168.112.%d), its real address %lu.%lu.%lu.%lu", g_cabinet, g_linkCount, 10 + g_cabinet,
               ip & 0xFF, ip >> 8 & 0xFF, ip >> 16 & 0xFF, ip >> 24);
#ifndef _WIN64
        if (g_mkdxExe)
            mkdx_pcb_hold();
#endif
    }
    else
        wl_log("namco: cabinet %d (192.168.112.%d), alone", g_cabinet, 10 + g_cabinet);
}

// ------------------------------------------------------------------------------
// AMAuthd (AMCUS\AMAuthd.exe): the cabinet's ALL.Net authentication daemon. The game asks it through
// COM (class {4603BB03-058D-43D9-B96F-639BE908C1ED}, interface IAuth, a local server: AMAuthd
// registers its class object when it starts). Played by windowsloader as its own program, with the
// game's [Game.mkdx] settings. It looks up the shop's routers to tell the line's type
// (tenporouter.loc, nbgi.loc, bbrouter.loc: broadband; dslrouter.loc, mobirouter.loc), counts the
// hops to naominet.jp (GetRTTAndHopCount, which hung for minutes where the PC's DNS answers every
// *.loc with an unreachable address), then posts ALL.Net's PowerOn to naominet.jp:80.
// ------------------------------------------------------------------------------

static char g_authServer[64]; // AUTH_SERVER, read on first use (the settings come after the program's module)

static const char *auth_server(void)
{
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    struct L
    {
        static BOOL CALLBACK load(PINIT_ONCE, PVOID, PVOID *)
        {
            wl_game_option("AUTH_SERVER", g_authServer, sizeof g_authServer);
            wl_log("amauthd: AUTH_SERVER = \"%s\"%s", g_authServer, g_authServer[0] ? "" : " (none: names left to the PC's DNS)");
            return TRUE;
        }
    };
    InitOnceExecuteOnce(&once, L::load, NULL, NULL);
    return g_authServer;
}

#define AMAUTH_LOOPBACK_STANDIN "192.168.92.1"

// AMAuthd's connections to naominet.jp's stand-in address (above) made to the server on this PC
static ULONG amauth_ipv4(const char *text)
{
    IN_ADDR a;
    return inet_pton(AF_INET, text, &a) == 1 ? a.s_addr : INADDR_NONE;
}

static int(WSAAPI *oamauth_connect)(SOCKET, const sockaddr *, int);
static int WSAAPI amauth_connect(SOCKET s, const sockaddr *to, int len)
{
    if (to && len >= (int)sizeof(sockaddr_in) && to->sa_family == AF_INET &&
        ((const sockaddr_in *)to)->sin_addr.s_addr == amauth_ipv4(AMAUTH_LOOPBACK_STANDIN))
    {
        sockaddr_in a = *(const sockaddr_in *)to;
        a.sin_addr.s_addr = amauth_ipv4(auth_server());
        static LONG logged;
        if (InterlockedIncrement(&logged) <= 3)
            wl_log("amauthd: connect to naominet.jp (port %u) made to %s", ntohs(a.sin_port), auth_server());
        return oamauth_connect(s, (const sockaddr *)&a, sizeof a);
    }
    return oamauth_connect(s, to, len);
}

static int(WSAAPI *oamauth_getaddrinfo)(PCSTR, PCSTR, const ADDRINFOA *, PADDRINFOA *);
static int WSAAPI amauth_getaddrinfo(PCSTR node, PCSTR service, const ADDRINFOA *hints, PADDRINFOA *result)
{
    const char *server = auth_server();
    const char *to = NULL;
    if (node && server[0])
    {
        if (!_stricmp(node, "naominet.jp") || !_stricmp(node, "tenporouter.loc") || !_stricmp(node, "bbrouter.loc") ||
            !_stricmp(node, "nbgi.loc"))
            to = server; // the routers too: found (broadband) and answering (below)
        // AMAuthd x64 (Wangan 6) refuses a router on the loopback ("invalid address"): with the server
        // on this PC, the routers are the cabinet's gateway (their pings answered all the same)
        // naominet.jp there a stand-in address of the cabinet's network, its connections sent to the server
        if (to && !strncmp(server, "127.", 4))
            to = _stricmp(node, "naominet.jp") ? "192.168.92.254" : AMAUTH_LOOPBACK_STANDIN;
        else if (!_stricmp(node, "dslrouter.loc") || !_stricmp(node, "mobirouter.loc"))
        {
            wl_log("amauthd: getaddrinfo \"%s\" -> not found (a broadband line)", node);
            if (result)
                *result = NULL;
            return WSAHOST_NOT_FOUND;
        }
    }
    int r = oamauth_getaddrinfo(to ? to : node, service, hints, result);
    wl_log("amauthd: getaddrinfo \"%s\"%s%s -> %d", node ? node : "", to ? " as " : "", to ? to : "", r);
    // The ALL.Net server, on the local network: reachable (windowsloader keeps games off it)
    if (!r && result && node && !_stricmp(node, "naominet.jp"))
        for (const ADDRINFOA *ai = *result; ai; ai = ai->ai_next)
            if (ai->ai_family == AF_INET && ai->ai_addr)
                wl_system_allow_address(((const struct sockaddr_in *)ai->ai_addr)->sin_addr.s_addr, "AMAuthd's naominet.jp");
    return r;
}

// The game looks the shop's router up itself too (its ALL.Net check, step 3: a traceroute to
// tenporouter.loc). A PC whose hosts file names it (10.69.69.254) passed; elsewhere the name was not
// found, the check ended (last_lib_error 103) and the game stayed offline with an empty title server.
// Its getaddrinfo is AMAuthd's above; its gethostbyname (ws2_32 #52) the same routers to AUTH_SERVER
static struct hostent *(WSAAPI *ogame_gethostbyname)(const char *);
static struct hostent *WSAAPI game_gethostbyname(const char *name)
{
    const char *server = auth_server();
    if (name && server[0] && (!_stricmp(name, "tenporouter.loc") || !_stricmp(name, "bbrouter.loc") || !_stricmp(name, "nbgi.loc")))
    {
        wl_log("namco: gethostbyname \"%s\" as %s", name, server);
        return ogame_gethostbyname(server);
    }
    return ogame_gethostbyname(name);
}

// One hop, 1 ms, to any address: the shop's router and naominet.jp behind it
static BOOL WINAPI amauth_GetRTTAndHopCount(ULONG to, ULONG *hops, ULONG maxHops, ULONG *rtt)
{
    if (hops)
        *hops = 1;
    if (rtt)
        *rtt = 1;
    static int logged;
    if (logged++ < 4)
        wl_log("amauthd: GetRTTAndHopCount %lu.%lu.%lu.%lu (max %lu) -> 1 hop, 1 ms", to & 0xFF, to >> 8 & 0xFF, to >> 16 & 0xFF, to >> 24,
               maxHops);
    return TRUE;
}

// Its pings (the router's check) answered at once, from the address asked
static DWORD WINAPI amauth_IcmpSendEcho(HANDLE icmp, ULONG to, void *data, WORD size, void *options, void *reply, DWORD replySize,
                                        DWORD timeout)
{
    if (!reply || replySize < sizeof(WlEchoReply) + size)
        return 0;
    WlEchoReply *r = (WlEchoReply *)reply;
    memset(r, 0, sizeof *r);
    r->address = to;
    r->status = 0; // IP_SUCCESS
    r->roundTrip = 1;
    r->dataSize = size;
    r->data = r + 1;
    if (data && size)
        memcpy(r + 1, data, size);
    static int logged;
    if (logged++ < 4)
        wl_log("amauthd: ping %lu.%lu.%lu.%lu answered", to & 0xFF, to >> 8 & 0xFF, to >> 16 & 0xFF, to >> 24);
    return 1;
}

// Wangan Midnight 6's AMAuthd (x64) pings its routers (tenporouter.loc, bbrouter.loc) itself: a raw
// ICMP socket, echo requests with sendto (its TTL raised one hop at a time), select and recvfrom for
// the answer. Its ICMP socket is a UDP socket that sends nothing (no administrator's rights needed),
// each echo request answered at once by its reply from the address pinged (IPv4 header + ICMP)
#define AMAUTH_ICMP_SOCKETS 8
static struct
{
    SOCKET s;
    int have;
    sockaddr_in from;
    unsigned char reply[20 + 1500];
    int size;
} g_amauthIcmp[AMAUTH_ICMP_SOCKETS];
static CRITICAL_SECTION g_amauthIcmpLock;

static int amauth_icmp_find(SOCKET s)
{
    for (int i = 0; i < AMAUTH_ICMP_SOCKETS; i++)
        if (g_amauthIcmp[i].s == s && s != INVALID_SOCKET && s != 0)
            return i;
    return -1;
}

static unsigned short amauth_sum(const unsigned char *p, int n)
{
    unsigned long sum = 0;
    for (int i = 0; i + 1 < n; i += 2)
        sum += (unsigned long)(p[i] << 8 | p[i + 1]);
    if (n & 1)
        sum += (unsigned long)(p[n - 1] << 8);
    while (sum >> 16)
        sum = (sum & 0xFFFF) + (sum >> 16);
    return (unsigned short)~sum;
}

static SOCKET(WSAAPI *oamauth_socket)(int, int, int);
static SOCKET WSAAPI amauth_socket(int af, int type, int protocol)
{
    static LONG seen;
    if (InterlockedIncrement(&seen) <= 8)
        wl_log("amauthd: socket(%d, %d, %d)", af, type, protocol);
    if (af != AF_INET || type != SOCK_RAW || protocol != IPPROTO_ICMP)
        return oamauth_socket(af, type, protocol);
    SOCKET s = oamauth_socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET)
        return s;
    EnterCriticalSection(&g_amauthIcmpLock);
    int i;
    for (i = 0; i < AMAUTH_ICMP_SOCKETS && g_amauthIcmp[i].s; i++)
        ;
    if (i < AMAUTH_ICMP_SOCKETS)
    {
        memset(&g_amauthIcmp[i], 0, sizeof g_amauthIcmp[i]);
        g_amauthIcmp[i].s = s;
    }
    LeaveCriticalSection(&g_amauthIcmpLock);
    static LONG logged;
    if (InterlockedIncrement(&logged) <= 2)
        wl_log("amauthd: its raw ICMP socket played by windowsloader (the routers' pings answered)");
    return s;
}

static int(WSAAPI *oamauth_closesocket)(SOCKET);
static int WSAAPI amauth_closesocket(SOCKET s)
{
    EnterCriticalSection(&g_amauthIcmpLock);
    int i = amauth_icmp_find(s);
    if (i >= 0)
        g_amauthIcmp[i].s = 0;
    LeaveCriticalSection(&g_amauthIcmpLock);
    return oamauth_closesocket(s);
}

static int(WSAAPI *oamauth_sendto)(SOCKET, const char *, int, int, const sockaddr *, int);
static int WSAAPI amauth_sendto(SOCKET s, const char *buf, int len, int flags, const sockaddr *to, int tolen)
{
    EnterCriticalSection(&g_amauthIcmpLock);
    int i = amauth_icmp_find(s);
    if (i < 0)
    {
        LeaveCriticalSection(&g_amauthIcmpLock);
        return oamauth_sendto(s, buf, len, flags, to, tolen);
    }
    if (buf && len >= 8 && len <= 1500 && (unsigned char)buf[0] == 8 && to && tolen >= (int)sizeof(sockaddr_in) && to->sa_family == AF_INET)
    {
        const sockaddr_in *dst = (const sockaddr_in *)to;
        unsigned char *r = g_amauthIcmp[i].reply;
        int total = 20 + len;
        memset(r, 0, 20);
        r[0] = 0x45;
        r[2] = (unsigned char)(total >> 8);
        r[3] = (unsigned char)total;
        r[8] = 64; // TTL
        r[9] = IPPROTO_ICMP;
        memcpy(r + 12, &dst->sin_addr, 4);
        r[16] = 127;
        r[19] = 1;
        unsigned short h = amauth_sum(r, 20);
        r[10] = (unsigned char)(h >> 8);
        r[11] = (unsigned char)h;
        memcpy(r + 20, buf, len);
        r[20] = 0; // echo reply
        r[22] = r[23] = 0;
        unsigned short c = amauth_sum(r + 20, len);
        r[22] = (unsigned char)(c >> 8);
        r[23] = (unsigned char)c;
        g_amauthIcmp[i].size = total;
        g_amauthIcmp[i].from = *dst;
        g_amauthIcmp[i].have = 1;
        static LONG logged;
        if (InterlockedIncrement(&logged) <= 3)
        {
            const unsigned char *a = (const unsigned char *)&dst->sin_addr;
            wl_log("amauthd: ping %u.%u.%u.%u answered", a[0], a[1], a[2], a[3]);
        }
    }
    LeaveCriticalSection(&g_amauthIcmpLock);
    return len;
}

static int(WSAAPI *oamauth_recvfrom)(SOCKET, char *, int, int, sockaddr *, int *);
static int WSAAPI amauth_recvfrom(SOCKET s, char *buf, int len, int flags, sockaddr *from, int *fromlen)
{
    EnterCriticalSection(&g_amauthIcmpLock);
    int i = amauth_icmp_find(s);
    if (i < 0)
    {
        LeaveCriticalSection(&g_amauthIcmpLock);
        return oamauth_recvfrom(s, buf, len, flags, from, fromlen);
    }
    if (!g_amauthIcmp[i].have)
    {
        LeaveCriticalSection(&g_amauthIcmpLock);
        wl_log("amauthd: recvfrom with nothing waiting");
        WSASetLastError(WSAEWOULDBLOCK);
        return SOCKET_ERROR;
    }
    int n = g_amauthIcmp[i].size < len ? g_amauthIcmp[i].size : len;
    static LONG dbg;
    if (InterlockedIncrement(&dbg) <= 6)
        wl_log("amauthd: recvfrom %d bytes (of %d) flags %d", n, len, flags);
    if (buf && n > 0)
        memcpy(buf, g_amauthIcmp[i].reply, n);
    if (from && fromlen && *fromlen >= (int)sizeof(sockaddr_in))
    {
        memcpy(from, &g_amauthIcmp[i].from, sizeof(sockaddr_in));
        *fromlen = sizeof(sockaddr_in);
    }
    if (!(flags & MSG_PEEK))
        g_amauthIcmp[i].have = 0;
    LeaveCriticalSection(&g_amauthIcmpLock);
    return n;
}

// select: an ICMP socket with its reply waiting is readable at once; one without is left out (never
// readable), the others asked of Windows
static int(WSAAPI *oamauth_select)(int, fd_set *, fd_set *, fd_set *, const timeval *);
static int WSAAPI amauth_select(int nfds, fd_set *rd, fd_set *wr, fd_set *ex, const timeval *timeout)
{
    if (!rd)
        return oamauth_select(nfds, rd, wr, ex, timeout);
    int ready = 0, ours = 0;
    fd_set mine;
    FD_ZERO(&mine);
    EnterCriticalSection(&g_amauthIcmpLock);
    for (u_int k = 0; k < rd->fd_count; k++)
    {
        int i = amauth_icmp_find(rd->fd_array[k]);
        if (i < 0)
            continue;
        ours++;
        if (g_amauthIcmp[i].have)
        {
            FD_SET(rd->fd_array[k], &mine);
            ready++;
        }
    }
    LeaveCriticalSection(&g_amauthIcmpLock);
    if (!ours)
        return oamauth_select(nfds, rd, wr, ex, timeout);
    static LONG dbg;
    if (InterlockedIncrement(&dbg) <= 6)
        wl_log("amauthd: select on its ICMP socket: %d ready, timeout %ld ms", ready, timeout ? (long)(timeout->tv_sec * 1000 + timeout->tv_usec / 1000) : -1L);
    if (ready)
    {
        *rd = mine;
        if (wr)
            FD_ZERO(wr);
        if (ex)
            FD_ZERO(ex);
        return ready;
    }
    // None ready: the ICMP sockets taken out, the rest waited for (or the timeout slept)
    fd_set rest;
    FD_ZERO(&rest);
    for (u_int k = 0; k < rd->fd_count; k++)
        if (amauth_icmp_find(rd->fd_array[k]) < 0)
            FD_SET(rd->fd_array[k], &rest);
    *rd = rest;
    if (!rest.fd_count && (!wr || !wr->fd_count) && (!ex || !ex->fd_count))
    {
        if (timeout)
            Sleep((DWORD)(timeout->tv_sec * 1000 + timeout->tv_usec / 1000));
        else
            Sleep(INFINITE);
        return 0;
    }
    return oamauth_select(nfds, rd, wr, ex, timeout);
}

// AMAuthd's own log (amdcfg-logfile=-: fprintf to its console) copied to windowsloader's
static int(__cdecl *oamauth_vfprintf)(FILE *, const char *, va_list);
static int __cdecl amauth_fprintf(FILE *f, const char *fmt, ...)
{
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(line, sizeof line - 1, fmt, ap);
    line[sizeof line - 1] = 0;
    va_end(ap);
    size_t n = strlen(line);
    while (n && (line[n - 1] == 10 || line[n - 1] == 13))
        line[--n] = 0;
    if (n)
        wl_log("amauthd| %s", line);
    if (!oamauth_vfprintf)
        return (int)n;
    va_start(ap, fmt);
    int r = oamauth_vfprintf(f, fmt, ap);
    va_end(ap);
    return r;
}

// WS2_32's functions imported by name or by number (AMAuthd x64: by number)
static int amauth_patch_ws2(HMODULE exe, const char *name, int ordinal, void *fn, void **original)
{
    return wl_patch_iat(exe, "WS2_32.dll", name, fn, original) || wl_patch_iat(exe, "WS2_32.dll", (const char *)(ULONG_PTR)ordinal, fn, original);
}

// Its Mucha daemon (MuchaBin\muchacd.exe, listening on 8765: board auth and update check against
// cacfg-auth_server_url) is started as it is: without it the game waits on its update check
static int amauthd_process(const char *app, const char *cmd)
{
    return strstr(cmd, "muchacd.exe") || strstr(app, "muchacd.exe") ? 2 : 0;
}

// muchacd, started as it is (not under windowsloader), writes its log and its pid file where
// AMConfig.ini says: 5 DX+'s at C:\ (C:\muchacd.log, C:\muchacd.pid), refused to a user, the daemon
// then stopped at once (AMAuthd's MUCHA_ERROR_APP_CONNECTION_FAILED, the game's E0534 AUTH NG). Those
// two files given to the temporary folder; a relative path (the 6's) kept
static BOOL(WINAPI *oamauth_CreateProcessA)(LPCSTR, LPSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCSTR,
                                            LPSTARTUPINFOA, LPPROCESS_INFORMATION);
static BOOL WINAPI amauth_CreateProcessA(LPCSTR app, LPSTR cmd, LPSECURITY_ATTRIBUTES pa, LPSECURITY_ATTRIBUTES ta, BOOL inherit, DWORD flags,
                                         LPVOID env, LPCSTR dir, LPSTARTUPINFOA si, LPPROCESS_INFORMATION pi)
{
    char line[2048], temp[MAX_PATH];
    DWORD t = GetTempPathA(MAX_PATH, temp);
    if (!cmd || !strstr(cmd, "muchacd.exe") || strlen(cmd) >= 1024 || !t || t >= MAX_PATH - 32)
        return oamauth_CreateProcessA(app, cmd, pa, ta, inherit, flags, env, dir, si, pi);
    size_t o = 0;
    int changed = 0;
    for (const char *c = cmd; *c && o < sizeof line - MAX_PATH - 32;)
    {
        const char *key = !_strnicmp(c, "logfile=", 8) ? "logfile=" : !_strnicmp(c, "pidfile=", 8) ? "pidfile=" : NULL;
        const char *end = key ? c + 8 + strcspn(c + 8, "\" ") : NULL;
        if (key && end - (c + 8) > 2 && c[9] == ':') // an absolute path: its name in the temporary folder
        {
            const char *name = c + 8;
            for (const char *s = c + 8; s < end; s++)
                if (*s == '\\' || *s == '/')
                    name = s + 1;
            o += (size_t)snprintf(line + o, sizeof line - o, "%s%swindowsloader-%.*s", key, temp, (int)(end - name), name);
            c = end;
            changed = 1;
        }
        else
            line[o++] = *c++;
    }
    line[o] = 0;
    if (!changed)
        return oamauth_CreateProcessA(app, cmd, pa, ta, inherit, flags, env, dir, si, pi);
    wl_log("amauthd: muchacd's log and pid file in the temporary folder: %s", line);
    return oamauth_CreateProcessA(app, line, pa, ta, inherit, flags, env, dir, si, pi);
}

// The ALL.Net server's time: AMAuthd sets the PC's clock to it (SetSystemTime). The PC keeps its own
static BOOL WINAPI amauth_SetSystemTime(const SYSTEMTIME *t)
{
    if (t)
        wl_log("amauthd: SetSystemTime %04u-%02u-%02u %02u:%02u:%02u UTC: the PC's clock left as it is", t->wYear, t->wMonth, t->wDay, t->wHour,
               t->wMinute, t->wSecond);
    return TRUE;
}

// ------------------------------------------------------------------------------
// The game's side of IAuth (v1.18): its CoCreateInstance of AMAuthd's class gives the game a proxy
// that forwards each method to AMAuthd's object and logs what it answers. The interface (from
// iauthdll.dll's MIDL tables): 32 methods, IUnknown's 3 then 29, each taking nothing or one pointer
// to a fixed-size structure (+0x24: 200 bytes, the daemon's state, the game's 40 places asking it)
// ------------------------------------------------------------------------------

static const GUID g_clsidAuth = {0x4603BB03, 0x058D, 0x43D9, {0xB9, 0x6F, 0x63, 0x9B, 0xE9, 0x08, 0xC1, 0xED}};

struct AuthProxy
{
    void **vtbl;
    IUnknown *inner;
    volatile LONG ref;
};

static void **g_authVtbl;
static CRITICAL_SECTION g_authLock;

static HRESULT forward0(AuthProxy *p, int n)
{
    typedef HRESULT(__stdcall * F)(void *);
    return ((F)(*(void ***)p->inner)[n])(p->inner);
}

static HRESULT forward1(AuthProxy *p, int n, void *a)
{
    typedef HRESULT(__stdcall * F)(void *, void *);
    return ((F)(*(void ***)p->inner)[n])(p->inner, a);
}

static void auth_logged(int n, HRESULT hr, const void *out)
{
    static LONG calls[32];
    static unsigned char last200[200];
    if (n == 9 && out && SUCCEEDED(hr))
    {
        EnterCriticalSection(&g_authLock);
        if (memcmp(last200, out, 200))
        {
            const unsigned char *b = (const unsigned char *)out;
            wl_log("namco: IAuth state (+0x24): +0x00 %d +0x04 %d +0x18 %d +0x1c %d +0xa0 %d +0xa8 %d +0xb0 %I64d +0xb8 %d +0xbc %d +0xc0 %d +0xc4 %d",
                   *(int *)b, *(int *)(b + 4), *(int *)(b + 0x18), *(int *)(b + 0x1c), *(int *)(b + 0xa0), *(int *)(b + 0xa8),
                   *(__int64 *)(b + 0xb0), *(int *)(b + 0xb8), *(int *)(b + 0xbc), *(int *)(b + 0xc0), *(int *)(b + 0xc4));
            wl_log_hex("namco: IAuth state +0x00", b, 0x40);
            memcpy(last200, out, 200);
        }
        LeaveCriticalSection(&g_authLock);
        return;
    }
    if (InterlockedIncrement(&calls[n]) <= 3)
        wl_log("namco: IAuth method %d (+0x%x) -> 0x%08lx", n, n * 4, (unsigned long)hr);
}

// Each (method, caller in the game) logged once with its count so far: which code polls AMAuthd
static void auth_caller(int n, void *ret, HRESULT hr)
{
    static struct
    {
        int n;
        void *ret;
    } seen[64];
    static LONG count;
    EnterCriticalSection(&g_authLock);
    int i, k = (int)count;
    for (i = 0; i < k; i++)
        if (seen[i].n == n && seen[i].ret == ret)
            break;
    if (i == k && k < 64)
    {
        seen[k].n = n;
        seen[k].ret = ret;
        count = k + 1;
        unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
        wl_log("namco: IAuth method %d first asked from MK_AGP3_FINAL.exe+0x%lx -> 0x%08lx", n, (unsigned long)((unsigned char *)ret - exe),
               (unsigned long)hr);
    }
    LeaveCriticalSection(&g_authLock);
}

template <int N> static HRESULT __stdcall auth_m0(AuthProxy *p)
{
    HRESULT hr = forward0(p, N);
    auth_caller(N, _ReturnAddress(), hr);
    auth_logged(N, hr, NULL);
    return hr;
}

// Mucha's board authentication (+0x48, 3808 bytes), which AMAuthd answers 0x80070005 until its daemon
// has authenticated (it never asks, with ALL.Net as the cabinet's authentication): answered as Mucha's
// response would fill it (AMAuthd's copy of its fields, +0x40e060): the five URLs, the country and
// the place, the shop's name and nickname, its areas. The values ArcServer's boardauth.do gives
static void mucha_info(unsigned char *b)
{
    memset(b, 0, 0xEE0);
    char host[96];
    snprintf(host, sizeof host, "%s", "srv.idac.legitech.ovh");
    static const struct
    {
        int at, size;
        const char *fmt;
    } f[] = {{0x000, 256, "https://%s/charge/"}, {0x100, 256, "https://%s/file/"}, {0x200, 256, "https://%s/url1/"},
             {0x300, 256, "https://%s/url2/"},   {0x400, 256, "https://%s/url3/"}, {0x500, 16, "JPN"},
             {0x510, 16, "JPN0128C"},            {0x520, 256, "ArcServer"},        {0x620, 128, "ArcServer"},
             {0x6A0, 64, "008"},                 {0x6E0, 64, "009"},               {0x720, 64, "010"},
             {0x760, 64, "011"},                 {0xBA0, 64, "1"},                 {0xC80, 128, "ArcServer"},
             {0xD00, 128, "ArcServer"}};
    for (int i = 0; i < (int)(sizeof f / sizeof f[0]); i++)
        snprintf((char *)b + f[i].at, f[i].size, f[i].fmt, host);
}

template <int N> static HRESULT __stdcall auth_m1(AuthProxy *p, void *a)
{
    HRESULT hr = forward1(p, N, a);
    auth_caller(N, _ReturnAddress(), hr);
    // AMAuthd's state (+0x24, 200 bytes): its Mucha part (+0x20 the board authentication's state, 2
    // done; +0x24 > 0) stays 1 and 0, its daemon never authenticating: the boot check's UPDATE CHECK
    // (exe+0x203f58, its test exe+0x12f0) then waited its 7200 frames (2 minutes) and showed NG.
    // Shown done, as the Mucha information windowsloader answers (method 18)
    if (N == 9 && SUCCEEDED(hr) && a)
    {
        int *mucha = (int *)((unsigned char *)a + 0x20);
        if (mucha[0] != 2)
        {
            static LONG logged;
            if (!InterlockedExchange(&logged, 1))
                wl_log("namco: AMAuthd's Mucha state %d/%d shown as authenticated (the boot check's UPDATE CHECK passes)", mucha[0], mucha[1]);
            mucha[0] = 2;
            if (mucha[1] <= 0)
                mucha[1] = 1;
        }
    }
    if (N == 18 && FAILED(hr) && a)
    {
        static LONG logged;
        if (!InterlockedExchange(&logged, 1))
            wl_log("namco: IAuth Mucha info (+0x48) -> 0x%08lx from AMAuthd: answered by windowsloader (the updates taken as checked)", (unsigned long)hr);
        mucha_info((unsigned char *)a);
        return S_OK;
    }
    auth_logged(N, hr, a);
    return hr;
}

static HRESULT __stdcall auth_qi(AuthProxy *p, REFIID iid, void **out)
{
    HRESULT hr = p->inner->QueryInterface(iid, out);
    if (SUCCEEDED(hr) && out && *out == (void *)p->inner)
    {
        p->inner->Release();
        InterlockedIncrement(&p->ref);
        *out = p;
    }
    return hr;
}

static ULONG __stdcall auth_addref(AuthProxy *p)
{
    return (ULONG)InterlockedIncrement(&p->ref);
}

static ULONG __stdcall auth_release(AuthProxy *p)
{
    LONG r = InterlockedDecrement(&p->ref);
    if (!r)
    {
        p->inner->Release();
        delete p;
    }
    return (ULONG)r;
}

static void wangan_server_uri(const char *uri);

#ifdef _WIN64
// x64 (Wangan Midnight 6's AMAuthd, its IAuth not Mario Kart's: other methods, other arguments): each
// method forwarded with the four registers' arguments as they came (the x64 convention: the callee
// pops nothing, the arguments a method does not take are not looked at), its answer logged only
template <int N> static HRESULT auth_mx(AuthProxy *p, void *a, void *b, void *c)
{
    typedef HRESULT (*F)(void *, void *, void *, void *);
    HRESULT hr = ((F)(*(void ***)p->inner)[N])(p->inner, a, b, c);
    static LONG calls;
    if (InterlockedIncrement(&calls) <= 3)
        wl_log("namco: IAuth method %d (+0x%x) -> 0x%08lx", N, N * 8, (unsigned long)hr);
    // Method 9: ALL.Net's uri (the game server)
    if (N == 9 && SUCCEEDED(hr) && a && (unsigned long long)a > 0x10000)
    {
        char uri[256];
        memcpy(uri, a, sizeof uri - 1);
        uri[sizeof uri - 1] = 0;
        wangan_server_uri(uri);
    }
    // The answers' first bytes, the first three times they change (what the game waits on)
    if (SUCCEEDED(hr) && a && (unsigned long long)a > 0x10000)
    {
        static unsigned char last[0x100];
        static int have;
        EnterCriticalSection(&g_authLock);
        if (have < 3 && memcmp(last, a, sizeof last))
        {
            memcpy(last, a, sizeof last);
            have++;
            char what[48];
            snprintf(what, sizeof what, "namco: IAuth method %d's answer", N);
            wl_log_hex(what, last, sizeof last);
        }
        LeaveCriticalSection(&g_authLock);
    }
    return hr;
}

template <int... N> struct AuthSeq
{
};
template <int K, int... N> struct AuthMake : AuthMake<K - 1, K - 1, N...>
{
};
template <int... N> struct AuthMake<3, N...>
{
    typedef AuthSeq<N...> type;
};

template <int... N> static void auth_fill(void **v, AuthSeq<N...>)
{
    void *m[] = {(void *)auth_mx<N>...};
    for (size_t i = 0; i < sizeof m / sizeof m[0]; i++)
        v[3 + i] = m[i];
}
#endif

static void auth_build_vtbl(void)
{
#ifdef _WIN64
    // 64 places: more than the interface has (the game calls only its own methods)
    static void *w[64];
    w[0] = (void *)auth_qi;
    w[1] = (void *)auth_addref;
    w[2] = (void *)auth_release;
    auth_fill(w, AuthMake<64>::type());
    g_authVtbl = w;
#else
    // The methods taking a pointer (MIDL stack 12): 9 10 11 14 18 19, and 3 5 23 (a long)
    static void *v[32] = {(void *)auth_qi, (void *)auth_addref, (void *)auth_release, (void *)auth_m1<3>, (void *)auth_m0<4>,
                          (void *)auth_m1<5>, (void *)auth_m0<6>, (void *)auth_m0<7>, (void *)auth_m0<8>, (void *)auth_m1<9>,
                          (void *)auth_m1<10>, (void *)auth_m1<11>, (void *)auth_m0<12>, (void *)auth_m0<13>, (void *)auth_m1<14>,
                          (void *)auth_m0<15>, (void *)auth_m0<16>, (void *)auth_m0<17>, (void *)auth_m1<18>, (void *)auth_m1<19>,
                          (void *)auth_m0<20>, (void *)auth_m0<21>, (void *)auth_m0<22>, (void *)auth_m1<23>, (void *)auth_m0<24>,
                          (void *)auth_m0<25>, (void *)auth_m0<26>, (void *)auth_m0<27>, (void *)auth_m0<28>, (void *)auth_m0<29>,
                          (void *)auth_m0<30>, (void *)auth_m0<31>};
    g_authVtbl = v;
#endif
}

static const GUID g_iidAuth = {0x045A5150, 0xD2B3, 0x4590, {0xA3, 0x8B, 0xC1, 0x15, 0x86, 0x78, 0xE1, 0xAC}};

// IAuth's proxy (AMCUS\iauthdll.dll, its CLSID the interface's IID) registered in the game itself: the
// game no longer depends on HKCU's Interface key being seen (from Explorer, its CoCreateInstance came
// back E_NOINTERFACE while the same launch from a shell worked)
// Wangan 5 online: its copy has no AMCUS folder of its own; [Game.wmmt5] AMCUS names another one
// (5 DX+'s: the same AMAuthd and iauthdll.dll), where the proxy is taken when the game's is missing
static wchar_t g_authProxyDir[MAX_PATH];

static void auth_register_proxy(const wchar_t *relative)
{
    // Once per thread: a class object registered from a single-threaded apartment is seen only there
    // (Wangan 6 asks again from another thread: 0x8007007e, the registry's proxy not found)
    // Again when no longer there: an apartment's CoUninitialize takes its registrations away (Wangan 5
    // asks a second time, 30 s after its first, from the same thread: 0x8007007e without this)
    IUnknown *still = NULL;
    if (SUCCEEDED(CoGetClassObject(g_iidAuth, CLSCTX_INPROC_SERVER, NULL, IID_IUnknown, (void **)&still)) && still)
    {
        still->Release();
        return;
    }
    CLSID ps;
    HRESULT have = CoGetPSClsid(g_iidAuth, &ps);
    wl_log("namco: IAuth's proxy in the registry: 0x%08lx", (unsigned long)have);
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, path, MAX_PATH);
    wchar_t *slash = wcsrchr(path, L'\\');
    if (!n || n >= MAX_PATH || !slash || (size_t)(slash - path) + wcslen(relative) + 2 >= MAX_PATH)
        return;
    wcscpy(slash + 1, relative);
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES && g_authProxyDir[0] && wcslen(g_authProxyDir) + 16 < MAX_PATH)
        swprintf(path, MAX_PATH, L"%s\\iauthdll.dll", g_authProxyDir);
    HMODULE dll = LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!dll)
    {
        wl_log("namco: IAuth's proxy %ls not loaded (error %lu)", path, GetLastError());
        return;
    }
    typedef HRESULT(STDAPICALLTYPE * GetClassObject)(REFCLSID, REFIID, LPVOID *);
    GetClassObject get = (GetClassObject)(void *)GetProcAddress(dll, "DllGetClassObject");
    IUnknown *factory = NULL;
    HRESULT hr = get ? get(g_iidAuth, IID_IUnknown, (void **)&factory) : E_NOINTERFACE;
    DWORD cookie = 0;
    if (SUCCEEDED(hr))
        hr = CoRegisterClassObject(g_iidAuth, factory, CLSCTX_INPROC_SERVER, REGCLS_MULTIPLEUSE, &cookie);
    if (SUCCEEDED(hr))
        hr = CoRegisterPSClsid(g_iidAuth, g_iidAuth);
    wl_log("namco: IAuth's proxy registered in this process from %ls -> 0x%08lx", path, (unsigned long)hr);
}

// AMAuthd's side: launched from Explorer, its object answered IUnknown but not IAuth (its stub not
// found), the game then offline. The stub registered the same way before AMAuthd serves its class.
static HRESULT(WINAPI *oamauth_CoRegisterClassObject)(REFCLSID, LPUNKNOWN, DWORD, DWORD, LPDWORD);
static HRESULT WINAPI amauth_CoRegisterClassObject(REFCLSID cls, LPUNKNOWN unk, DWORD ctx, DWORD flags, LPDWORD cookie)
{
    if (IsEqualCLSID(cls, g_clsidAuth))
        auth_register_proxy(L"iauthdll.dll");
    return oamauth_CoRegisterClassObject(cls, unk, ctx, flags, cookie);
}

// Wangan Midnight 6: AMAuthd asked only when the game is online (AUTH_SERVER); offline, the class
// is left unregistered as before (the game's own "auth: can't get instance", no 30 s wait)
static int (*g_authWanted)(void);
static const char *auth_server(void);

static HRESULT(WINAPI *omkdx_CoCreateInstance)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *);
static HRESULT WINAPI mkdx_CoCreateInstance(REFCLSID cls, LPUNKNOWN outer, DWORD ctx, REFIID iid, LPVOID *out)
{
    if (IsEqualCLSID(cls, g_clsidAuth) && g_authWanted && !g_authWanted())
        return omkdx_CoCreateInstance(cls, outer, ctx, iid, out);
    if (IsEqualCLSID(cls, g_clsidAuth))
        auth_register_proxy(L"AMCUS\\iauthdll.dll");
    HRESULT hr = omkdx_CoCreateInstance(cls, outer, ctx, iid, out);
    if (IsEqualCLSID(cls, g_clsidAuth))
    {
        // The game asks once, at boot: AMAuthd, started a few seconds before, may not serve its class
        // yet (E_NOINTERFACE seen, the game then offline for good). Asked again for up to 30 seconds.
        for (int i = 0; FAILED(hr) && i < 60; i++)
        {
            if (i == 0)
                wl_log("namco: AMAuthd's IAuth -> 0x%08lx, asked again until AMAuthd answers (30 s at most)", (unsigned long)hr);
            Sleep(500);
            hr = omkdx_CoCreateInstance(cls, outer, ctx, iid, out);
        }
        wl_log("namco: AMAuthd's IAuth -> 0x%08lx%s", (unsigned long)hr, SUCCEEDED(hr) ? ": the game online, its calls logged" : " (offline)");
        if (SUCCEEDED(hr) && out && *out)
        {
            // Online: its title server (ALL.Net's uri, WinHTTP) may be reached (Wangan: OpenSSL on
            // its own sockets, the server's address allowed with the settings)
            if (!g_authWanted)
                wl_system_allow_winhttp("Mario Kart DX online through AMAuthd");
            AuthProxy *p = new AuthProxy;
            p->vtbl = g_authVtbl;
            p->inner = (IUnknown *)*out;
            p->ref = 1;
            *out = p;
        }
    }
    return hr;
}

#ifndef _WIN64 // the two hooks below are 32-bit (Mario Kart's exe)
// v1.18's own log (its debug traces, "----- PlayerAMIDInfo -----" and the rest): every line goes through
// one writer (exe+0x468d60: cdecl level, text, length; esi its channel), copied to windowsloader's log
static void *omkdx_log_write;
static void __cdecl mkdx_log_line(int level, const char *text, int len)
{
    if (!text || len <= 0)
        return;
    while (len > 0 && (text[len - 1] == '\n' || text[len - 1] == '\r'))
        len--;
    if (len > 0)
        wl_log("mkdx log %d: %.*s", level, len, text);
}
static __declspec(naked) void mkdx_log_write(void)
{
    __asm {
        pushad
        push dword ptr [esp + 32 + 12]
        push dword ptr [esp + 36 + 8]
        push dword ptr [esp + 40 + 4]
        call mkdx_log_line
        add esp, 12
        popad
        jmp dword ptr [omkdx_log_write]
    }
}

// v1.18's ALL.Net check (exe+0x461ee0, this in esi): its state, as each caller sees it, logged when it changes
static void *omkdx_netcheck;
static void __cdecl mkdx_netcheck_seen(int state, void *ret)
{
    static struct
    {
        void *ret;
        int state;
    } last[8];
    for (int i = 0; i < 8; i++)
        if (last[i].ret == ret || !last[i].ret)
        {
            if (!last[i].ret || last[i].state != state)
            {
                last[i].ret = ret;
                last[i].state = state;
                wl_log("namco: ALL.Net check state %d (asked from MK_AGP3_FINAL.exe+0x%lx)", state,
                       (unsigned long)((unsigned char *)ret - (unsigned char *)GetModuleHandleW(NULL)));
            }
            return;
        }
}
static __declspec(naked) void mkdx_netcheck(void)
{
    __asm {
        push ebp
        mov ebp, esp
        call dword ptr [omkdx_netcheck]
        push eax
        push dword ptr [ebp + 4]
        push eax
        call mkdx_netcheck_seen
        add esp, 8
        pop eax
        pop ebp
        ret
    }
}
#endif

// Wangan 6: the game compares the key's cabinet ID with AMAuthd's serial (WritableConfig.ini
// serialID: "auth: start(): pcb_serial mismatch", the game server never asked). AMAuthd reads a copy
// of the file (in the temporary folder) whose serialID is the key's; the game's file is left as it is
static const char *wangan_cabinet_id(const char *name);
static char g_amauthWritable[MAX_PATH];

static void amauth_writable_copy(const char *serial);
static const char *amauth_wangan(const char *which);
static const char *g_amauthWhich; // the Wangan by AMCUS's folder, WANGAN read when the file is opened

static FILE *(__cdecl *oamauth_Fiopen)(const char *, int, int);
static FILE *__cdecl amauth_Fiopen(const char *file, int mode, int prot)
{
    size_t n = file ? strlen(file) : 0;
    // The copy made at the first reading: the settings (WANGAN, the launcher's --set) are not yet
    // loaded when AMAuthd starts (the 5 from the 5 DX+'s AMCUS then given the 5 DX+'s serial)
    static int copied;
    if (!copied && g_amauthWhich && n >= 18 && !_stricmp(file + n - 18, "WritableConfig.ini") && !(mode & 2))
    {
        copied = 1;
        amauth_writable_copy(wangan_cabinet_id(amauth_wangan(g_amauthWhich)));
    }
    if (g_amauthWritable[0] && n >= 18 && !_stricmp(file + n - 18, "WritableConfig.ini") && !(mode & 2 /* out */))
        return oamauth_Fiopen(g_amauthWritable, mode, prot);
    return oamauth_Fiopen(file, mode, prot);
}

static void amauth_writable_copy(const char *serial)
{
    char text[8192];
    FILE *in = fopen("WritableConfig.ini", "rb");
    size_t size = in ? fread(text, 1, sizeof text - 1, in) : 0;
    if (in)
        fclose(in);
    text[size] = 0;
    char out[8192 + 128];
    size_t o = 0;
    int done = 0, netID = 0;
    for (const char *line = text; *line;)
    {
        const char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line + 1) : strlen(line);
        if (!_strnicmp(line, "serialID=", 9))
        {
            o += (size_t)snprintf(out + o, sizeof out - o, "serialID=%s\r\n", serial);
            done = 1;
        }
        else if (!_strnicmp(line, "netID=", 6) && strspn(line + 6, "\r\n") == len - 6)
            ; // empty: given below
        else if (o + len < sizeof out - 64)
        {
            netID |= !_strnicmp(line, "netID=", 6);
            memcpy(out + o, line, len);
            o += len;
        }
        line += len;
    }
    if (!done)
        o += (size_t)snprintf(out + o, sizeof out - o, "[RuntimeConfig]\r\nserialID=%s\r\n", serial);
    // netID: the serial AMAuthd sends to ALL.Net (PowerOn's serial: the server refuses a request
    // without one). The 6's file has one; 5 DX+'s AMCUS has no file (its own on F:): the key's serial
    if (!netID)
        o += (size_t)snprintf(out + o, sizeof out - o, "netID=%.11s\r\n", serial);
    char dir[MAX_PATH];
    DWORD d = GetTempPathA(MAX_PATH, dir);
    if (!d || d + 40 >= MAX_PATH)
        return;
    snprintf(g_amauthWritable, sizeof g_amauthWritable, "%swindowsloader-WritableConfig.ini", dir);
    FILE *f = fopen(g_amauthWritable, "wb");
    if (!f)
    {
        g_amauthWritable[0] = 0;
        return;
    }
    fwrite(out, 1, o, f);
    fclose(f);
    wl_log("amauthd: WritableConfig.ini read from %s, serialID the key's: %s", g_amauthWritable, serial);
}

// The Wangan AMAuthd serves: its folder's (which), or [Game.<folder's game>] WANGAN's when AMCUS is
// another's (the 5 has none of its own: the 5 DX+'s, WANGAN wmmt5). Read again once the settings are
// loaded (at AMAuthd's start they are not yet: then the folder's)
static const char *amauth_wangan(const char *which)
{
    if (!which)
        return NULL;
    char section[32], wangan[16] = "";
    snprintf(section, sizeof section, "Game.%s", which);
    wl_settings_get(section, "WANGAN", "", wangan, sizeof wangan);
    const char *w = !strcmp(wangan, "wmmt5") ? "wmmt5" : !strcmp(wangan, "wmmt5dxp") ? "wmmt5dxp" : !strcmp(wangan, "wmmt6") ? "wmmt6" : which;
    if (w != which)
        wl_log("amauthd: WANGAN = %s: AMAuthd for %s (its key's serial)", w, w);
    return w;
}

static int amauthd_start(const wchar_t *dir, const char **name, const char **title)
{
    // The game's settings: one AUTH_SERVER for all. Its game by the program beside AMCUS: Wangan
    // Midnight 6's (wmn6r.exe), 5's or 5 DX+'s (wmn5r.exe, 5 DX+ by its key's library), or Mario Kart
    // DX's; [Game.amauthd] WANGAN says which Wangan when AMCUS is another's (the 5 has none of its own)
    wchar_t game[MAX_PATH];
    swprintf(game, MAX_PATH, L"%s..\\wmn6r.exe", dir);
    int wmmt6 = GetFileAttributesW(game) != INVALID_FILE_ATTRIBUTES;
    swprintf(game, MAX_PATH, L"%s..\\wmn5r.exe", dir);
    int wmmt5 = !wmmt6 && GetFileAttributesW(game) != INVALID_FILE_ATTRIBUTES;
    swprintf(game, MAX_PATH, L"%s..\\hasp_windows_x64_106482.dll", dir);
    int dxp = wmmt5 && GetFileAttributesW(game) != INVALID_FILE_ATTRIBUTES;
    wl_game_use_options("amauthd");
    const char *which = wmmt6 ? "wmmt6" : dxp ? "wmmt5dxp" : wmmt5 ? "wmmt5" : NULL;
    // Its settings' section stays the folder's game (the launcher's --set Game.KEY goes there); WANGAN
    // read from it without fixing the section yet (wl_game_option would, before the name is known)
    *name = which ? which : "mkdx";
    which = amauth_wangan(which);
    *title = !which                       ? "AMAuthd (Mario Kart Arcade GP DX's ALL.Net authentication)"
             : !strcmp(which, "wmmt6")    ? "AMAuthd (Wangan Midnight Maximum Tune 6's ALL.Net authentication)"
             : !strcmp(which, "wmmt5dxp") ? "AMAuthd (Wangan Midnight Maximum Tune 5 DX+'s ALL.Net authentication)"
                                          : "AMAuthd (Wangan Midnight Maximum Tune 5's ALL.Net authentication)";
    wl_log("game: %s", *title);
    HMODULE exe = GetModuleHandleW(NULL);
    void *was;
    if (!wl_patch_iat(exe, "WS2_32.dll", "getaddrinfo", (void *)amauth_getaddrinfo, (void **)&oamauth_getaddrinfo))
        wl_log("amauthd: getaddrinfo not in the import table: naominet.jp left to the PC's DNS");
    if (!wl_patch_iat(exe, "IPHLPAPI.DLL", "GetRTTAndHopCount", (void *)amauth_GetRTTAndHopCount, &was))
        wl_log("amauthd: GetRTTAndHopCount not in the import table");
    wl_patch_iat(exe, "IPHLPAPI.DLL", "IcmpSendEcho", (void *)amauth_IcmpSendEcho, &was);
    wl_patch_iat(exe, "KERNEL32.dll", "SetSystemTime", (void *)amauth_SetSystemTime, &was);
    wl_patch_iat(exe, "KERNEL32.dll", "CreateProcessA", (void *)amauth_CreateProcessA, (void **)&oamauth_CreateProcessA);
    if (HMODULE crt = GetModuleHandleA("MSVCR100.dll"))
    {
        oamauth_vfprintf = (int(__cdecl *)(FILE *, const char *, va_list))(void *)GetProcAddress(crt, "vfprintf");
        wl_patch_iat(exe, "MSVCR100.dll", "fprintf", (void *)amauth_fprintf, &was);
    }
    // x64 (Wangan 6): its routers pinged on a raw ICMP socket
    InitializeCriticalSection(&g_amauthIcmpLock);
    int icmp = amauth_patch_ws2(exe, "socket", 23, (void *)amauth_socket, (void **)&oamauth_socket);
    wl_log("amauthd: socket in the import table: %s", icmp ? "yes" : "no");
    if (icmp)
    {
        amauth_patch_ws2(exe, "sendto", 20, (void *)amauth_sendto, (void **)&oamauth_sendto);
        amauth_patch_ws2(exe, "recvfrom", 17, (void *)amauth_recvfrom, (void **)&oamauth_recvfrom);
        amauth_patch_ws2(exe, "select", 18, (void *)amauth_select, (void **)&oamauth_select);
        amauth_patch_ws2(exe, "closesocket", 3, (void *)amauth_closesocket, (void **)&oamauth_closesocket);
        amauth_patch_ws2(exe, "connect", 4, (void *)amauth_connect, (void **)&oamauth_connect);
    }
    if (!wl_patch_iat(exe, "ole32.dll", "CoRegisterClassObject", (void *)amauth_CoRegisterClassObject, (void **)&oamauth_CoRegisterClassObject))
        wl_log("amauthd: CoRegisterClassObject not in the import table");
    if (which)
    {
        g_amauthWhich = *name;
        if (!wl_patch_iat(exe, "MSVCP100.dll", "?_Fiopen@std@@YAPEAU_iobuf@@PEBDHH@Z", (void *)amauth_Fiopen, (void **)&oamauth_Fiopen))
            wl_log("amauthd: WritableConfig.ini read as it is (its serialID may not be the key's)");
    }
    wl_system_set_process_handler(amauthd_process);
    return 1;
}

// v1.05 and v1.06: the same, and their test menu's camera and wheel's force turned on
// v1.05 and v1.06: the same, and their test menu's camera and wheel's force turned on

// ------------------------------------------------------------------------------
// System ES3X: Wangan Midnight Maximum Tune 5 (wmn5r.exe, x64, Direct3D 11, 2014) and 5 DX+ (the
// same program's name, 2016). The cabinet's Sentinel HASP key is reached through
// hasp_windows_x64_109906.dll (5 DX+: _106482), imported by number: login, logout, get_size, read,
// decrypt and write (5 DX+) are windowsloader's (the import table's entries). The key's memory:
// 0xD40 bytes, the cabinet's ID at 0xD00 with its sum after it, two records at 0x10 and 0x20 (their
// values, the size and the places from OpenParrot's WMMT5.cpp; decrypt leaves the data as it is,
// as there)
// ------------------------------------------------------------------------------

#define HASP_STATUS_OK 0
#define DONGLE_SIZE 0xD40

static unsigned char g_dongle[DONGLE_SIZE];

static unsigned int __stdcall hasp_login(unsigned int feature, void *vendorCode, unsigned int *handle)
{
    wl_log("hasp: login, feature %u", feature);
    if (handle)
        *handle = 1;
    return HASP_STATUS_OK;
}

static unsigned int __stdcall hasp_logout(unsigned int handle)
{
    wl_log("hasp: logout");
    return HASP_STATUS_OK;
}

static unsigned int __stdcall hasp_get_size(unsigned int handle, unsigned int file, unsigned int *size)
{
    wl_log("hasp: get_size, file %u", file);
    if (size)
        *size = DONGLE_SIZE;
    return HASP_STATUS_OK;
}

static unsigned int __stdcall hasp_read(unsigned int handle, unsigned int file, unsigned int offset, unsigned int length, void *buffer)
{
    static int logged;
    if (logged++ < 50)
        wl_log("hasp: read, file %u, offset 0x%x, %u bytes", file, offset, length);
    if (!buffer)
        return HASP_STATUS_OK;
    memset(buffer, 0, length);
    if (offset < DONGLE_SIZE)
        memcpy(buffer, g_dongle + offset, offset + length <= DONGLE_SIZE ? length : DONGLE_SIZE - offset);
    return HASP_STATUS_OK;
}

static unsigned int __stdcall hasp_decrypt(unsigned int handle, void *buffer, unsigned int length)
{
    static int logged;
    if (logged++ < 20)
        wl_log("hasp: decrypt, %u bytes (left as they are)", length);
    return HASP_STATUS_OK;
}

// 5 DX+: written into the memory above (not kept once the game ends)
static unsigned int __stdcall hasp_write(unsigned int handle, unsigned int file, unsigned int offset, unsigned int length, const void *buffer)
{
    static int logged;
    if (logged++ < 50)
        wl_log("hasp: write, file %u, offset 0x%x, %u bytes", file, offset, length);
    if (buffer && offset < DONGLE_SIZE)
        memcpy(g_dongle + offset, buffer, offset + length <= DONGLE_SIZE ? length : DONGLE_SIZE - offset);
    return HASP_STATUS_OK;
}

// dll: the key's library the game imports, hasp_windows_x64_109906.dll (5) or _106482 (5 DX+); id:
// the cabinet's, its first four digits the game's (2722 the 5's, 2783 5 DX+'s, compared with 0xadf
// at +0x89db0d: E1911 otherwise)
static char g_dongleId[13];

// The cabinet's ID (not a terminal: 13 at its 5th place, 11 for a terminal; OpenParrot's), its
// bytes' sum and that sum's complement at the memory's end
static void dongle_id(const char *id)
{
    snprintf(g_dongleId, sizeof g_dongleId, "%s", id);
    unsigned sum = 0;
    for (int i = 0; i < 12; i++)
        sum += (unsigned char)id[i];
    memcpy(g_dongle + 0xD00, id, 12);
    g_dongle[0xD3E] = (unsigned char)sum;
    g_dongle[0xD3F] = (unsigned char)~sum;
}

static void wangan_dongle(const char *dll, const char *id)
{
    static const unsigned char record[16] = {0, 0, 0, 0x01, 0, 0, 0, 0x0A, 0, 0, 0, 0x04, 0x3B, 0x6B, 0x40, 0x87};
    g_dongle[0] = 0x01;
    memcpy(g_dongle + 0x10, record, sizeof record);
    memcpy(g_dongle + 0x20, record, sizeof record);
    dongle_id(id);
    static const struct
    {
        int ordinal;
        void *function;
        const char *name;
    } hasp[] = {
        {13, (void *)hasp_login, "hasp_login"}, {14, (void *)hasp_logout, "hasp_logout"}, {7, (void *)hasp_get_size, "hasp_get_size"},
        {15, (void *)hasp_read, "hasp_read"},   {2, (void *)hasp_decrypt, "hasp_decrypt"},  {17, (void *)hasp_write, "hasp_write"},
    };
    HMODULE exe = GetModuleHandleW(NULL);
    for (int i = 0; i < (int)(sizeof hasp / sizeof hasp[0]); i++)
        if (!wl_patch_iat(exe, dll, MAKEINTRESOURCEA(hasp[i].ordinal), hasp[i].function, NULL) && hasp[i].function != (void *)hasp_write)
            wl_log("hasp: %s (#%d) not in the import table", hasp[i].name, hasp[i].ordinal); // write: 5 DX+'s only
}

// ------------------------------------------------------------------------------
// Wangan Midnight 5's terminal: the arcade's card machine (192.168.92.20), which the cabinets hear
// on the multicast group 225.0.0.1, port 50765 (the game listens there on all its addresses,
// +0x87b5a5). Silent, the cabinet stops 35 s after its boot check on E0505 "Network disconnection
// error". Its six packets in free play are those of OpenParrot's terminal emulator (OpenParrot,
// src/Functions/Games/ES3X/WMMT5.cpp, GPL-3.0, Teknogods): a 4-byte header (01, the sender's kind
// 04, the length that follows), a protobuf message with the terminal's serial (272211990002), its
// packet's number (offset 33) and its settings, then its CRC-32 (MSB first, 0x04C11DB7 from
// 0xFFFFFFFF, big-endian), which the game checks (+0x87bb42). They are sent as OpenParrot sends
// them, one every 8 ms, but to this PC only (127.0.0.1:50765): nothing reaches the local network.
// Heard, the terminal is kept in the game's list: OpenParrot's three NOPs in its scanner
// (+0x87bd6e) are not needed
// ------------------------------------------------------------------------------

static const unsigned char g_terminal1[79] = {
    0x01, 0x04, 0x4B, 0x00, 0x12, 0x14, 0x0A, 0x00, 0x10, 0x04, 0x18, 0x00, 0x20, 0x00, 0x28, 0x00,
    0x30, 0x00, 0x38, 0x00, 0x40, 0x00, 0x48, 0x00, 0x50, 0x00, 0x1A, 0x02, 0x5A, 0x00, 0x2A, 0x12,
    0x08, 0x12, 0x12, 0x0C, 0x32, 0x37, 0x32, 0x32, 0x31, 0x31, 0x39, 0x39, 0x30, 0x30, 0x30, 0x32,
    0x18, 0x00, 0x30, 0x03, 0x4A, 0x08, 0x08, 0x01, 0x10, 0x01, 0x18, 0x00, 0x20, 0x00, 0x52, 0x0B,
    0x08, 0x64, 0x10, 0xDE, 0x0F, 0x18, 0x05, 0x20, 0x00, 0x28, 0x00, 0xEC, 0x72, 0x00, 0x41,
};
static const unsigned char g_terminal2[139] = {
    0x01, 0x04, 0x87, 0x00, 0x12, 0x14, 0x0A, 0x00, 0x10, 0x04, 0x18, 0x00, 0x20, 0x00, 0x28, 0x00,
    0x30, 0x00, 0x38, 0x00, 0x40, 0x00, 0x48, 0x00, 0x50, 0x00, 0x1A, 0x02, 0x5A, 0x00, 0x2A, 0x12,
    0x08, 0x14, 0x12, 0x0C, 0x32, 0x37, 0x32, 0x32, 0x31, 0x31, 0x39, 0x39, 0x30, 0x30, 0x30, 0x32,
    0x18, 0x00, 0x30, 0x03, 0x42, 0x3A, 0x08, 0x01, 0x10, 0x03, 0x18, 0x02, 0x20, 0x02, 0x28, 0x04,
    0x30, 0x01, 0x38, 0x01, 0x40, 0x00, 0x48, 0x00, 0x50, 0x02, 0x58, 0x60, 0x60, 0x60, 0x68, 0x60,
    0x70, 0x60, 0x78, 0x60, 0x80, 0x01, 0x60, 0x88, 0x01, 0x60, 0x90, 0x01, 0x60, 0x98, 0x01, 0x00,
    0xA0, 0x01, 0xE2, 0xBA, 0xAC, 0xD4, 0x05, 0xA8, 0x01, 0x04, 0xB0, 0x01, 0x24, 0xB8, 0x01, 0x00,
    0x4A, 0x08, 0x08, 0x01, 0x10, 0x01, 0x18, 0x00, 0x20, 0x00, 0x52, 0x0B, 0x08, 0x64, 0x10, 0xDE,
    0x0F, 0x18, 0x05, 0x20, 0x00, 0x28, 0x00, 0x99, 0x4E, 0xC6, 0x14,
};
static const unsigned char g_terminal3[79] = {
    0x01, 0x04, 0x4B, 0x00, 0x12, 0x14, 0x0A, 0x00, 0x10, 0x04, 0x18, 0x00, 0x20, 0x00, 0x28, 0x00,
    0x30, 0x00, 0x38, 0x00, 0x40, 0x00, 0x48, 0x00, 0x50, 0x00, 0x1A, 0x02, 0x5A, 0x00, 0x2A, 0x12,
    0x08, 0x19, 0x12, 0x0C, 0x32, 0x37, 0x32, 0x32, 0x31, 0x31, 0x39, 0x39, 0x30, 0x30, 0x30, 0x32,
    0x18, 0x00, 0x30, 0x03, 0x4A, 0x08, 0x08, 0x01, 0x10, 0x01, 0x18, 0x00, 0x20, 0x00, 0x52, 0x0B,
    0x08, 0x64, 0x10, 0xDE, 0x0F, 0x18, 0x05, 0x20, 0x00, 0x28, 0x00, 0x89, 0x93, 0x3A, 0x22,
};
static const unsigned char g_terminal4[139] = {
    0x01, 0x04, 0x87, 0x00, 0x12, 0x14, 0x0A, 0x00, 0x10, 0x04, 0x18, 0x00, 0x20, 0x00, 0x28, 0x00,
    0x30, 0x00, 0x38, 0x00, 0x40, 0x00, 0x48, 0x00, 0x50, 0x00, 0x1A, 0x02, 0x5A, 0x00, 0x2A, 0x12,
    0x08, 0x2E, 0x12, 0x0C, 0x32, 0x37, 0x32, 0x32, 0x31, 0x31, 0x39, 0x39, 0x30, 0x30, 0x30, 0x32,
    0x18, 0x00, 0x30, 0x03, 0x42, 0x3A, 0x08, 0x01, 0x10, 0x03, 0x18, 0x02, 0x20, 0x02, 0x28, 0x04,
    0x30, 0x01, 0x38, 0x01, 0x40, 0x00, 0x48, 0x00, 0x50, 0x02, 0x58, 0x60, 0x60, 0x60, 0x68, 0x60,
    0x70, 0x60, 0x78, 0x60, 0x80, 0x01, 0x60, 0x88, 0x01, 0x60, 0x90, 0x01, 0x60, 0x98, 0x01, 0x00,
    0xA0, 0x01, 0xF0, 0xBA, 0xAC, 0xD4, 0x05, 0xA8, 0x01, 0x04, 0xB0, 0x01, 0x24, 0xB8, 0x01, 0x00,
    0x4A, 0x08, 0x08, 0x01, 0x10, 0x01, 0x18, 0x00, 0x20, 0x00, 0x52, 0x0B, 0x08, 0x64, 0x10, 0xDE,
    0x0F, 0x18, 0x05, 0x20, 0x00, 0x28, 0x00, 0x55, 0x42, 0x47, 0xD5,
};
static const unsigned char g_terminal5[79] = {
    0x01, 0x04, 0x4B, 0x00, 0x12, 0x14, 0x0A, 0x00, 0x10, 0x04, 0x18, 0x00, 0x20, 0x00, 0x28, 0x00,
    0x30, 0x00, 0x38, 0x00, 0x40, 0x00, 0x48, 0x00, 0x50, 0x00, 0x1A, 0x02, 0x5A, 0x00, 0x2A, 0x12,
    0x08, 0x2F, 0x12, 0x0C, 0x32, 0x37, 0x32, 0x32, 0x31, 0x31, 0x39, 0x39, 0x30, 0x30, 0x30, 0x32,
    0x18, 0x00, 0x30, 0x03, 0x4A, 0x08, 0x08, 0x01, 0x10, 0x01, 0x18, 0x00, 0x20, 0x00, 0x52, 0x0B,
    0x08, 0x64, 0x10, 0xDE, 0x0F, 0x18, 0x05, 0x20, 0x00, 0x28, 0x00, 0x9C, 0xC9, 0xE0, 0x73,
};
static const unsigned char g_terminal6[139] = {
    0x01, 0x04, 0x87, 0x00, 0x12, 0x14, 0x0A, 0x00, 0x10, 0x04, 0x18, 0x00, 0x20, 0x00, 0x28, 0x00,
    0x30, 0x00, 0x38, 0x00, 0x40, 0x00, 0x48, 0x00, 0x50, 0x00, 0x1A, 0x02, 0x5A, 0x00, 0x2A, 0x12,
    0x08, 0x6A, 0x12, 0x0C, 0x32, 0x37, 0x32, 0x32, 0x31, 0x31, 0x39, 0x39, 0x30, 0x30, 0x30, 0x32,
    0x18, 0x00, 0x30, 0x03, 0x42, 0x3A, 0x08, 0x01, 0x10, 0x03, 0x18, 0x02, 0x20, 0x02, 0x28, 0x04,
    0x30, 0x01, 0x38, 0x01, 0x40, 0x00, 0x48, 0x00, 0x50, 0x02, 0x58, 0x60, 0x60, 0x60, 0x68, 0x60,
    0x70, 0x60, 0x78, 0x60, 0x80, 0x01, 0x60, 0x88, 0x01, 0x60, 0x90, 0x01, 0x60, 0x98, 0x01, 0x00,
    0xA0, 0x01, 0xF1, 0xBA, 0xAC, 0xD4, 0x05, 0xA8, 0x01, 0x04, 0xB0, 0x01, 0x24, 0xB8, 0x01, 0x00,
    0x4A, 0x08, 0x08, 0x01, 0x10, 0x01, 0x18, 0x00, 0x20, 0x00, 0x52, 0x0B, 0x08, 0x64, 0x10, 0xDE,
    0x0F, 0x18, 0x05, 0x20, 0x00, 0x28, 0x00, 0x26, 0xB7, 0x89, 0xD0,
};

// The packets sent: the six above, with the terminal's serial of the game (bytes 36 to 47). 5 DX+
// shows the 5's in red (TERMINAL UNIT S/N, then "TERMINAL UNIT LINK NG"): its terminals are 2783
// ones, OpenParrot's 278311042069. The CRC made again over the packet but its last four bytes
static struct
{
    unsigned char bytes[160]; // the longest (139) and a revision of up to 5 bytes in place of 1
    int size;
} g_terminalPackets[6];

static unsigned terminal_crc(const unsigned char *data, int size)
{
    unsigned c = 0xFFFFFFFF;
    for (int i = 0; i < size; i++)
    {
        c ^= (unsigned)data[i] << 24;
        for (int k = 0; k < 8; k++)
            c = c & 0x80000000 ? c << 1 ^ 0x04C11DB7 : c << 1;
    }
    return c;
}

// Wangan online: the terminal's BatchSetting (field 8) carries its software_revision (field 19),
// which the game compares with its own (6: exe+0x1e18114, given by AMAuthd's update check; 5 and
// 5 DX+ the same, Wangan::revisionAt: E2401 REVISION MISMATCH otherwise). The recorded packets have
// 0; the game's own value written in them
static volatile int *g_terminalRevisionAt;
static int g_terminalFeature6; // the 6: its GameFeatureVersion made the server's (below)
// Online, its HeartBeat (field 5) says the terminal reaches the game server (server_comm, field 3:
// 1): 0, the cabinet waits on GAME SERVER CONNECT CHECK after the server's answers
static volatile int g_terminalServerComm;
static char g_terminalSerial[13];

static int terminal_varint(unsigned char *out, unsigned v)
{
    int n = 0;
    do
    {
        out[n] = (unsigned char)(v & 0x7F);
        v >>= 7;
        if (v)
            out[n] |= 0x80;
        n++;
    } while (v);
    return n;
}

static void terminal_packets(const char *serial, int revision = 0)
{
    static const struct
    {
        const unsigned char *bytes;
        int size;
    } packets[] = {
        {g_terminal1, sizeof g_terminal1}, {g_terminal2, sizeof g_terminal2}, {g_terminal3, sizeof g_terminal3},
        {g_terminal4, sizeof g_terminal4}, {g_terminal5, sizeof g_terminal5}, {g_terminal6, sizeof g_terminal6},
    };
    if (serial != g_terminalSerial)
        snprintf(g_terminalSerial, sizeof g_terminalSerial, "%s", serial);
    for (int i = 0; i < 6; i++)
    {
        unsigned char *b = g_terminalPackets[i].bytes;
        int size = packets[i].size;
        memcpy(b, packets[i].bytes, size);
        // BatchSetting (0x42, its length after it) and its software_revision (0x98 0x01, one byte 0)
        for (int k = 4; revision && k + 1 < size; k++)
            if (b[k] == 0x42 && b[k + 1] < 0x80)
            {
                int end = k + 2 + b[k + 1], at = -1;
                for (int j = k + 2; j + 2 < end; j++)
                    if (b[j] == 0x98 && b[j + 1] == 0x01 && b[j + 2] == 0x00)
                    {
                        at = j + 2;
                        break;
                    }
                unsigned char v[5];
                int n = terminal_varint(v, (unsigned)revision);
                if (at < 0 || size + n - 1 > (int)sizeof g_terminalPackets[i].bytes || b[k + 1] + n - 1 >= 0x80)
                    break;
                memmove(b + at + n, packets[i].bytes + at + 1, size - at - 1);
                memcpy(b + at, v, n);
                size += n - 1;
                b[k + 1] = (unsigned char)(b[k + 1] + n - 1);
                b[2] = (unsigned char)(size - 4);
                b[3] = (unsigned char)((size - 4) >> 8);
                break;
            }
        memcpy(b + 36, g_terminalSerial, 12);
        if (b[30] == 0x2A && b[48] == 0x18) // HeartBeat's server_comm (0x18, one byte)
            b[49] = g_terminalServerComm ? 1 : 0;
        // Online, its GameFeatureVersion (field 10: 100, 2014, 5 recorded on a 5) made the server's
        // (register_system_info: 9, 2022, 7), the same length. 6 only: ArcServer gives the 5 and the
        // 5 DX+ the recorded one (100, 2014, 5)
        for (int k = 4; g_terminalServerComm && g_terminalFeature6 && k + 12 < size; k++)
            if (!memcmp(b + k, "RdÞ", 9))
            {
                memcpy(b + k + 2, "	æ", 7);
                break;
            }
        unsigned crc = terminal_crc(b, size - 4);
        b[size - 4] = (unsigned char)(crc >> 24);
        b[size - 3] = (unsigned char)(crc >> 16);
        b[size - 2] = (unsigned char)(crc >> 8);
        b[size - 1] = (unsigned char)crc;
        g_terminalPackets[i].size = size;
    }
}

#define SINK_PORT 50766 // the terminal's socket, where the game's sends to other machines go

// Where the game's socket on 50765 and the terminal's are: 127.0.0.1 alone; linked, the PC's address
// of LINK, which two cabinets on one PC (a test: LINK = two of its addresses) do not share
static ULONG g_wanganHome = 0x0100007F; // network order

static DWORD WINAPI terminal_thread(LPVOID)
{
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa))
        return 0;
    wl_busy_enter(); // the terminal's socket is not the game's
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET)
    {
        wl_log("namco: the terminal's socket: error %d", WSAGetLastError());
        return 0;
    }
    // On 127.0.0.1:50766 (linked: the PC's address of LINK), it is also where the game's sends to
    // other machines go (cabinet_WSASendTo): it reads nothing, its small buffer once full drops them
    sockaddr_in me = {};
    me.sin_family = AF_INET;
    me.sin_port = htons(SINK_PORT);
    me.sin_addr.s_addr = g_wanganHome;
    const unsigned char *h = (const unsigned char *)&g_wanganHome;
    int small = 4096;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char *)&small, sizeof small);
    if (bind(s, (const sockaddr *)&me, sizeof me))
        wl_log("namco: the terminal's socket on %u.%u.%u.%u:%d: error %d", h[0], h[1], h[2], h[3], SINK_PORT, WSAGetLastError());
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_port = htons(50765);
    to.sin_addr.s_addr = g_wanganHome;
    wl_log("namco: the arcade's terminal (free play) sends its packets to %u.%u.%u.%u:50765", h[0], h[1], h[2], h[3]);
    int errors = 0;
    int revision = 0, comm = 0;
    for (unsigned n = 0;; n++)
    {
        if (n % 120 == 0 && ((g_terminalRevisionAt && *g_terminalRevisionAt != revision) || g_terminalServerComm != comm))
        {
            if (g_terminalRevisionAt)
                revision = *g_terminalRevisionAt;
            comm = g_terminalServerComm;
            terminal_packets(g_terminalSerial, revision);
            wl_log("namco: the terminal's software revision made the game's: %d, server_comm %d", revision, comm);
        }
        int i = n % 6;
        const char *packet = (const char *)g_terminalPackets[i].bytes;
        if (sendto(s, packet, g_terminalPackets[i].size, 0, (const sockaddr *)&to, sizeof to) != g_terminalPackets[i].size && errors++ < 5)
            wl_log("namco: the terminal's packet %d: error %d", i + 1, WSAGetLastError());
        Sleep(8);
    }
}

// The packets come from 127.0.0.1, and the game keeps the terminals it hears by their address
// (+0x87bc65): it is shown the terminal's, 192.168.92.20. Its receives on port 50765 (boost::asio,
// overlapped, a completion port) are noted with the place of their sender's address, rewritten
// when GetQueuedCompletionStatus gives them back
#define TERMINAL_PORT 50765
#define TERMINAL_ADDRESS 0x145CA8C0u // 192.168.92.20, in network order

// Linked (link.h, [Game.<name>] LINK), the game's receives on its other sockets too (the race's):
// what comes from a PC of LINK is shown from its cabinet's address, what comes from another machine
// dropped
static int g_wanganLinked;

static SRWLOCK g_recvLock = SRWLOCK_INIT;
static struct
{
    LPWSAOVERLAPPED ov;
    sockaddr_in *from;
    SOCKET s;
    const char *data; // its first buffer
    int terminal;     // on port 50765, where the terminal's packets come
} g_recvs[64];
static SOCKET g_terminalSockets[4];

static int terminal_socket(SOCKET s)
{
    for (int i = 0; i < 4; i++)
        if (g_terminalSockets[i] == s)
            return 1;
    sockaddr_in me = {};
    int size = sizeof me;
    if (getsockname(s, (sockaddr *)&me, &size) || me.sin_family != AF_INET || ntohs(me.sin_port) != TERMINAL_PORT)
        return 0;
    for (int i = 0; i < 4; i++)
        if (!g_terminalSockets[i])
        {
            g_terminalSockets[i] = s;
            break;
        }
    return 1;
}

// What a cabinet announces (a wm5.protobuf.Message after a 4-byte header, a CRC-32 after it): its
// information's system_mode (3 attract, 4 entry and race) and sync_id (sint32), its
// drive_cabinet_state's event_mode, vs_ok; each change logged, per cabinet. The game counts a
// cabinet when its system_mode is 3 to 5 and its event_mode its own (+0x56b550, the 5): two, a player
// may accept or challenge a VS
static int pb_varint(const unsigned char *d, int n, int *i, unsigned long long *v)
{
    *v = 0;
    for (int shift = 0; *i < n && shift < 64; shift += 7)
    {
        unsigned char b = d[(*i)++];
        *v |= (unsigned long long)(b & 0x7F) << shift;
        if (!(b & 0x80))
            return 1;
    }
    return 0;
}

// Field number wanted of a message (varint), or of a message in it (inner != 0): -1000 absent
static long long pb_field(const unsigned char *d, int n, int outer, int inner)
{
    int i = 0;
    unsigned long long tag, v;
    while (i < n && pb_varint(d, n, &i, &tag))
    {
        int field = (int)(tag >> 3), wire = (int)(tag & 7);
        if (wire == 0)
        {
            if (!pb_varint(d, n, &i, &v))
                break;
            if (!inner && field == outer)
                return (long long)v;
        }
        else if (wire == 2)
        {
            if (!pb_varint(d, n, &i, &v) || v > (unsigned long long)(n - i))
                break;
            if (inner && field == outer)
                return pb_field(d + i, (int)v, inner, 0);
            i += (int)v;
        }
        else if (wire == 5)
            i += 4;
        else if (wire == 1)
            i += 8;
        else
            break;
    }
    return -1000;
}

static void wangan_state(int pc, const char *data, int n)
{
    if (!data || n < 9 || pc < 1 || pc > 8)
        return;
    const unsigned char *d = (const unsigned char *)data + 4;
    int size = n - 8;
    long long mode = pb_field(d, size, 9, 1), sync = pb_field(d, size, 9, 2), event = pb_field(d, size, 7, 11), vs = pb_field(d, size, 4, 0);
    static long long last[8][4];
    static int seen[8];
    static volatile LONG logged;
    long long *l = last[pc - 1];
    if (seen[pc - 1] && mode == l[0] && sync == l[1] && (event == -1000 || event == l[2]) && vs == l[3])
        return;
    if (!seen[pc - 1] || mode != l[0] || sync != l[1] || vs != l[3] || (event != -1000 && event != l[2]))
    {
        if (event != -1000 || !seen[pc - 1])
            l[2] = event; // -1000: not announced yet
        seen[pc - 1] = 1;
        l[0] = mode, l[1] = sync, l[3] = vs;
        if (InterlockedIncrement(&logged) <= 400)
            wl_log("namco: link: cabinet %d (board ID %u) announces system_mode %lld, sync %lld, event_mode %lld, vs_ok %lld", pc, (unsigned char)data[1],
                   mode, sync == -1000 ? -1000 : (sync >> 1) ^ -(sync & 1), event == -1000 ? l[2] : event, vs);
    }
}

// The cabinet alone: its packets on port 50765 from another machine are not given to the
// game (0 bytes, which it drops). Two Wangan on the same network with the same PCB ID saw each
// other: E2403 "Duplicate Board ID error" ("同一の基板IDの筐体が存在します" on a Japanese build).
// Linked, a PC of LINK's packets are kept, shown from its cabinet's address (192.168.92.(10 + k)).
// 1: the packet is to be dropped
static int from_terminal(sockaddr_in *from, int terminal, SOCKET s, const char *data, int n)
{
    if (from->sin_family != AF_INET || from->sin_addr.s_addr == TERMINAL_ADDRESS) // the terminal's, shown already
        return 0;
    // LINK = AUTO's announcements (link.cpp, "WLLINK1 ...") share the port 50765: broadcast, they
    // reach the game's socket too (Windows gives a broadcast to each socket on the port), not a
    // cabinet's packet
    if (data && n >= 8 && !memcmp(data, "WLLINK1 ", 8))
        return 1;
    // This PC's own: the terminal's socket (linked: on the PC's address of LINK, port 50766; two
    // cabinets on one PC may be 127.0.0.1 and 127.0.0.2)
    int home = g_wanganLinked ? from->sin_addr.s_addr == g_wanganHome && from->sin_port == htons(SINK_PORT)
                              : from->sin_addr.s_addr == htonl(INADDR_LOOPBACK);
    if (g_wanganLinked && !home)
    {
        int pc = wl_link_pc_of(from->sin_addr.s_addr);
        if (!pc && wl_link_pc_of(wl_link_to_real(from->sin_addr.s_addr)))
            return 0; // a cabinet's, shown already (a receive done at once, then its completion)
        if (pc)
        {
            wl_link_traffic("received from", pc, from, s, data, n);
            if (pc != wl_link_cabinet())
                wangan_state(pc, data, n);
            wl_link_to_game(from);
            return 0;
        }
    }
    if (!terminal)
        return g_wanganLinked && !home;
    if (!home)
    {
        static unsigned seen[8];
        static int seenCount;
        int known = 0;
        for (int i = 0; i < seenCount; i++)
            known |= seen[i] == from->sin_addr.s_addr;
        if (!known && seenCount < 8)
        {
            seen[seenCount++] = from->sin_addr.s_addr;
            const unsigned char *a = (const unsigned char *)&from->sin_addr.s_addr;
            wl_log("namco: a packet from %u.%u.%u.%u (another cabinet on the network) not given to the game", a[0], a[1], a[2], a[3]);
        }
        return 1;
    }
    from->sin_addr.s_addr = TERMINAL_ADDRESS;
    static int logged;
    if (!logged++)
        wl_log("namco: the terminal's packets shown to the game from 192.168.92.20");
    return 0;
}

// The game's own sends (boost::asio's WSASendTo, out of system.cpp's reach: its announcements to the
// other cabinets, its answers to the terminal) left the PC. Those to another machine go to
// 127.0.0.1:50766 instead, the terminal's socket, which reads nothing: they complete as sent, and no
// ICMP comes back (a closed port would fail the socket's next receive on WSAECONNRESET).
// Linked: those to a cabinet's address (192.168.92.(10 + k)) go to its PC of LINK; those to a group
// (its announcements to 225.0.0.1) to each other PC of LINK as well, by a sendto of their own
static int(WSAAPI *oWSASendTo)(SOCKET, LPWSABUF, DWORD, LPDWORD, DWORD, const sockaddr *, int, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);

// A datagram to a PC whose game does not listen yet (one cabinet started 3 s before the other)
// brings back an ICMP "port unreachable", which fails the socket's next receive (WSAECONNRESET):
// E0505 "Network disconnection error" at once. Before each send to a PC (a socket's handle may be
// another's after a close), the socket made deaf to those (SIO_UDP_CONNRESET off), as a lost
// datagram is on a network
static void wangan_no_reset(SOCKET s)
{
    BOOL report = FALSE;
    DWORD returned = 0;
    wl_busy_enter();
    int r = WSAIoctl(s, _WSAIOW(IOC_VENDOR, 12) /* SIO_UDP_CONNRESET */, &report, sizeof report, NULL, 0, &returned, NULL, NULL);
    DWORD err = WSAGetLastError();
    wl_busy_leave();
    static volatile LONG failed;
    if (r && InterlockedIncrement(&failed) <= 5)
        wl_log("namco: link: socket %Iu, its \"port unreachable\" errors left on: error %lu", (ULONG_PTR)s, err);
}

static void wangan_to_cabinets(SOCKET s, LPWSABUF buffers, DWORD count, const sockaddr_in *group)
{
    wangan_no_reset(s);
    char data[2048];
    int n = 0;
    for (DWORD i = 0; i < count && n < (int)sizeof data; i++)
    {
        int part = (int)buffers[i].len < (int)sizeof data - n ? (int)buffers[i].len : (int)sizeof data - n;
        memcpy(data + n, buffers[i].buf, part);
        n += part;
    }
    // Each PC of LINK, this one too: the game turns the group's loopback on (IP_MULTICAST_LOOP, before
    // its bind) and counts itself among the cabinets by its own announcements (+0x56b550, the 5): not
    // hearing them, it was alone, "Refuse VS", no challenge
    for (int k = 1; k <= wl_link_count(); k++)
    {
        if (!wl_link_ip(k))
            continue; // LINK = AUTO: a number no running cabinet has (else sent to 192.168.92.(10 + k) on the real network)
        sockaddr_in to = *group;
        to.sin_addr.s_addr = wl_link_to_real(htonl(0xC0A85C0Au + k));
        wl_busy_enter();
        int r = sendto(s, data, n, 0, (const sockaddr *)&to, sizeof to);
        DWORD err = WSAGetLastError();
        wl_busy_leave();
        if (r < 0)
        {
            static volatile LONG failed;
            if (InterlockedIncrement(&failed) <= 10)
                wl_log("namco: link: the game's packet to its group, for cabinet %d: error %lu", k, err);
        }
        else
            wl_link_traffic("sent (group) to", k, &to, s, data, n);
            if (k == wl_link_cabinet())
                wangan_state(k, data, n);
    }
}

static int WSAAPI cabinet_WSASendTo(SOCKET s, LPWSABUF buffers, DWORD count, LPDWORD sent, DWORD flags, const sockaddr *to, int toLen,
                                    LPWSAOVERLAPPED ov, LPWSAOVERLAPPED_COMPLETION_ROUTINE cr)
{
    const sockaddr_in *in = (const sockaddr_in *)to;
    if (!to || toLen < (int)sizeof(sockaddr_in) || in->sin_family != AF_INET || (ntohl(in->sin_addr.s_addr) >> 24) == 127)
        return oWSASendTo(s, buffers, count, sent, flags, to, toLen, ov, cr);
    if (g_wanganLinked && (ntohl(in->sin_addr.s_addr) & 0xF0000000) == 0xE0000000)
        wangan_to_cabinets(s, buffers, count, in);
    else if (g_wanganLinked)
    {
        sockaddr_in real = *in;
        real.sin_addr.s_addr = wl_link_to_real(in->sin_addr.s_addr);
        int pc = wl_link_pc_of(real.sin_addr.s_addr);
        if (pc)
        {
            wangan_no_reset(s);
            wl_link_traffic("sent to", pc, &real, s, count ? buffers[0].buf : NULL, count ? (int)buffers[0].len : 0);
            wl_busy_enter();
            int r = oWSASendTo(s, buffers, count, sent, flags, (const sockaddr *)&real, sizeof real, ov, cr);
            DWORD err = WSAGetLastError();
            wl_busy_leave();
            WSASetLastError(err);
            return r;
        }
    }
    static unsigned seen[8];
    static int seenCount;
    int known = 0;
    for (int i = 0; i < seenCount; i++)
        known |= seen[i] == in->sin_addr.s_addr;
    if (!known && seenCount < 8)
    {
        seen[seenCount++] = in->sin_addr.s_addr;
        const unsigned char *a = (const unsigned char *)&in->sin_addr.s_addr;
        wl_log("namco: the game's packets to %u.%u.%u.%u:%u kept on this PC", a[0], a[1], a[2], a[3], ntohs(in->sin_port));
    }
    sockaddr_in sink = {};
    sink.sin_family = AF_INET;
    sink.sin_port = htons(SINK_PORT);
    sink.sin_addr.s_addr = g_wanganHome;
    return oWSASendTo(s, buffers, count, sent, flags, (const sockaddr *)&sink, sizeof sink, ov, cr);
}

static int(WSAAPI *oWSARecvFrom)(SOCKET, LPWSABUF, DWORD, LPDWORD, LPDWORD, sockaddr *, LPINT, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
static int WSAAPI terminal_WSARecvFrom(SOCKET s, LPWSABUF buffers, DWORD count, LPDWORD received, LPDWORD flags, sockaddr *from, LPINT fromLen,
                                       LPWSAOVERLAPPED ov, LPWSAOVERLAPPED_COMPLETION_ROUTINE cr)
{
    int terminal = from && ov && !cr && terminal_socket(s), ours = terminal || (from && ov && !cr && g_wanganLinked);
    const char *data = count ? buffers[0].buf : NULL;
    if (ours)
    {
        AcquireSRWLockExclusive(&g_recvLock);
        int i = 0;
        for (; i < 64; i++)
            if (!g_recvs[i].ov)
            {
                g_recvs[i].ov = ov;
                g_recvs[i].from = (sockaddr_in *)from;
                g_recvs[i].s = s;
                g_recvs[i].data = data;
                g_recvs[i].terminal = terminal;
                break;
            }
        ReleaseSRWLockExclusive(&g_recvLock);
        static volatile LONG full;
        if (i == 64 && !InterlockedExchange(&full, 1))
            wl_log("namco: more than 64 receives at once: a sender's address left as it is");
    }
    int r = oWSARecvFrom(s, buffers, count, received, flags, from, fromLen, ov, cr);
    if (ours && !r) // done at once: its address is there already (the completion comes too)
        from_terminal((sockaddr_in *)from, terminal, s, data, received ? (int)*received : 0);
    return r;
}

static BOOL(WINAPI *oGetQueuedCompletionStatus)(HANDLE, LPDWORD, PULONG_PTR, LPOVERLAPPED *, DWORD);
static BOOL WINAPI terminal_GetQueuedCompletionStatus(HANDLE port, LPDWORD bytes, PULONG_PTR key, LPOVERLAPPED *ov, DWORD timeout)
{
    BOOL r = oGetQueuedCompletionStatus(port, bytes, key, ov, timeout);
    DWORD err = GetLastError();
    if (ov && *ov)
    {
        sockaddr_in *from = NULL;
        SOCKET s = INVALID_SOCKET;
        const char *data = NULL;
        int terminal = 0;
        AcquireSRWLockExclusive(&g_recvLock);
        for (int i = 0; i < 64; i++)
            if (g_recvs[i].ov == (LPWSAOVERLAPPED)*ov)
            {
                from = g_recvs[i].from;
                s = g_recvs[i].s;
                data = g_recvs[i].data;
                terminal = g_recvs[i].terminal;
                g_recvs[i].ov = NULL;
                break;
            }
        ReleaseSRWLockExclusive(&g_recvLock);
        if (from && r && from_terminal(from, terminal, s, data, bytes ? (int)*bytes : 0) && bytes)
            *bytes = 0;
    }
    SetLastError(err);
    return r;
}

// After its bind on port 50765, the game joins the group 225.0.0.1 on any of the PC's cards
// (boost::asio's join_group, the 5's +0x8761d0), and stops if Windows refuses (error 10065, no
// route for the group): "set_option" thrown 7.8 s after the start, its picture
// frozen, for the 5, 5 DX+ and 6 alike. Refused, the join is made on the loopback, or taken as done:
// the terminal's packets come to 127.0.0.1, the other cabinets' (linked) to the PC's own address,
// none by the group
static int(WSAAPI *osetsockopt)(SOCKET, int, int, const char *, int);
static int WSAAPI wangan_setsockopt(SOCKET s, int level, int name, const char *value, int len)
{
    int r = osetsockopt(s, level, name, value, len);
    if (level != IPPROTO_IP || name != IP_ADD_MEMBERSHIP || !value || len < (int)sizeof(ip_mreq))
        return r;
    DWORD err = r ? WSAGetLastError() : 0;
    const ip_mreq *m = (const ip_mreq *)value;
    const unsigned char *g = (const unsigned char *)&m->imr_multiaddr.s_addr, *c = (const unsigned char *)&m->imr_interface.s_addr;
    if (!r)
    {
        wl_log("namco: the game joins the group %u.%u.%u.%u (card %u.%u.%u.%u)", g[0], g[1], g[2], g[3], c[0], c[1], c[2], c[3]);
        return r;
    }
    ip_mreq loop = *m;
    loop.imr_interface.s_addr = htonl(INADDR_LOOPBACK);
    int again = osetsockopt(s, level, name, (const char *)&loop, sizeof loop);
    wl_log("namco: the game's join of the group %u.%u.%u.%u (card %u.%u.%u.%u) refused by Windows (error %lu): %s", g[0], g[1], g[2], g[3], c[0], c[1],
           c[2], c[3], err, again ? "taken as done" : "made on the loopback");
    WSASetLastError(0);
    return 0;
}

// The link (link.h, [Game.<name>] LINK and CABINET): cabinet k is 192.168.92.(10 + k) to the games,
// its own card there (cabinet 1's the address it has alone), the others LINK's PCs, each its own board
// ID and key serial (below). The game counts the cabinets by their announcements to the group, its own
// among them (wangan_to_cabinets): two, a player is asked "Select VS acceptance" (Accept VS: "Waiting
// for challenger"), and a player starting on another cabinet "Challenge other racers?"; yes, "A new
// challenger!" and both go to the VS mode's selection, then race (two cabinets on one PC as well)
// Linked, its socket on 50765 is on the PC's address of LINK rather than any (two cabinets on one PC
// each their own), the terminal's packets going there
static int(WSAAPI *owangan_bind)(SOCKET, const sockaddr *, int);
static int WSAAPI wangan_bind(SOCKET s, const sockaddr *a, int len)
{
    const sockaddr_in *in = (const sockaddr_in *)a;
    sockaddr_in home;
    if (a && len >= (int)sizeof(sockaddr_in) && in->sin_family == AF_INET && !in->sin_addr.s_addr && ntohs(in->sin_port) == TERMINAL_PORT)
    {
        home = *in;
        home.sin_addr.s_addr = g_wanganHome;
        a = (const sockaddr *)&home;
        len = sizeof home;
    }
    return owangan_bind(s, a, len);
}

// Linked, each cabinet its own board ID (基板ID, setting.lua's mPcbId, the second byte of its
// announcements): cabinet k's is k - 1, as the game reads it from setting.lua (a byte's reader,
// the 5's +0x94f5a0: the reader, the byte, its name), whatever its test menu set. Two cabinets on
// one PC with the same one saw each other as one
static DWORD g_wanganReadByte; // that reader's place (Wangan::readByte)
static void(__fastcall *oread_byte)(void *, unsigned char *, const char *);
static void __fastcall wangan_read_byte(void *reader, unsigned char *value, const char *name)
{
    oread_byte(reader, value, name);
    if (!value || !name || strcmp(name, "mPcbId"))
        return;
    unsigned char was = *value;
    *value = (unsigned char)(wl_link_cabinet() - 1);
    static volatile LONG logged;
    if (!InterlockedExchange(&logged, 1))
        wl_log("namco: link: the board ID (mPcbId) read as %d, cabinet %d's (setting.lua's %d)", *value, wl_link_cabinet(), was);
}

// The cabinets the game counts (the 5's +0x56b550, its InfoLocalLink: by board ID, 4 places of 0x60
// bytes from +0x60, each a Message received; counted when its information's system_mode is 3 to 5
// and its drive_cabinet_state's event_mode the cabinet's), each change logged with what each place
// holds: fewer than 2, no VS (one cabinet went to the mode's choice, the other accepting)
static int(__fastcall *ocount_cabinets)(void *);
static int __fastcall wangan_count_cabinets(void *link)
{
    int count = ocount_cabinets(link);
    unsigned char **v = (unsigned char **)((unsigned char *)link + 0x60);
    char text[300];
    int at = snprintf(text, sizeof text, "%d:", count);
    for (int i = 0; v[0] && v[1] && i < 4 && v[0] + 0x60 * (i + 1) <= v[1] && at < (int)sizeof text; i++)
    {
        unsigned char *slot = v[0] + 0x60 * i;
        unsigned flags = *(unsigned *)(slot + 0x5C);
        unsigned char *info = *(unsigned char **)(slot + 0x48), *state = *(unsigned char **)(slot + 0x38);
        int mode = flags & 0x100 && info && *(unsigned *)(info + 0x28) & 1 ? *(int *)(info + 0x10) : -1;
        int event = flags & 0x40 && state && *(unsigned *)(state + 0x44) & 0x400 ? *(int *)(state + 0x38) : -1;
        at += snprintf(text + at, sizeof text - at, " [%d: mode %d, event %d]", i, mode, event);
    }
    static char last[300];
    static volatile LONG logged;
    if (strcmp(text, last) && InterlockedIncrement(&logged) <= 300)
    {
        snprintf(last, sizeof last, "%s", text);
        wl_log("namco: link: the game counts %s", text);
    }
    return count;
}

static void wangan_link(void);

// The link's settings, then the terminal started, its address known
static void wangan_link_settings(void)
{
    wangan_link();
    CloseHandle(CreateThread(NULL, 0, terminal_thread, NULL, 0, NULL));
}

static void wangan_link(void)
{
    if (!wl_link_settings(GetModuleHandleW(NULL)))
        return;
    wl_link_virtual_net_from("192.168.92", 11);
    HMODULE exe = GetModuleHandleW(NULL);
    if (!wl_patch_iat(exe, "WS2_32.dll", MAKEINTRESOURCEA(2), (void *)wangan_bind, (void **)&owangan_bind) &&
        !wl_patch_iat(exe, "WS2_32.dll", "bind", (void *)wangan_bind, (void **)&owangan_bind))
        wl_log("namco: link: bind not in the import table: two cabinets on one PC would share the port 50765");
    static const unsigned char countStart[7] = {0x48, 0x8B, 0xC4, 0x57, 0x41, 0x54, 0x41}; // mov rax, rsp; push rdi; push r12
    if (g_wanganReadByte == 0x94F5A0 && !memcmp((unsigned char *)exe + 0x56B550, countStart, sizeof countStart)) // the 5's
        wl_hook_code((unsigned char *)exe + 0x56B550, (void *)wangan_count_cabinets, (void **)&ocount_cabinets, "the cabinets counted (log)");
    static const unsigned char start[3] = {0x4D, 0x85, 0xC0}; // test r8, r8
    if (g_wanganReadByte && !memcmp((unsigned char *)exe + g_wanganReadByte, start, 3))
        wl_hook_code((unsigned char *)exe + g_wanganReadByte, (void *)wangan_read_byte, (void **)&oread_byte, "the board ID read (setting.lua)");
    else
        wl_log("namco: link: setting.lua's byte reader not found: the board ID is the test menu's");
    int k = wl_link_cabinet();
    static unsigned char mac[6] = {0x00, 0x18, 0xD8, 0x00, 0x00, 0x0B};
    mac[5] = (unsigned char)(0x0A + k);
    wl_netenv_fake(0xC0A85C0Au + k, 0xC0A85CFE, mac);
    g_wanganHome = wl_link_to_real(htonl(0xC0A85C0Au + k));
    // Each cabinet its own key's serial, which its announcements carry (heart_beat.pcb_serial), as each
    // key of an arcade has its own. Cabinet k: the last four digits plus k - 1
    if (k > 1 && g_dongleId[0])
    {
        char id[13];
        snprintf(id, sizeof id, "%.8s%04d", g_dongleId, (atoi(g_dongleId + 8) + k - 1) % 10000);
        dongle_id(id);
    }
    g_wanganLinked = 1;
    wl_log("game: Wangan Midnight linked, cabinet %d of %d (192.168.92.%d, board ID %d, key serial %s)", k, wl_link_count(), 10 + k, k - 1,
           g_dongleId);
}

static int exists(const wchar_t *dir, const wchar_t *name)
{
    wchar_t path[MAX_PATH];
    swprintf(path, MAX_PATH, L"%s%s", dir, name);
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

// The names the game looks up (its servers, its routers), each logged once
static int(WSAAPI *ogetaddrinfo)(PCSTR, PCSTR, const ADDRINFOA *, PADDRINFOA *);
// The game's connections (boost.asio: ConnectEx, from WSAIoctl) logged with their outcome: the game
// server's address and port, and the error when the connection does not start
// The game server: the uri AMAuthd gives the game (IAuth, https://host:port), its address found once
static sockaddr_in g_wanganServer;

static void wangan_server_uri(const char *uri)
{
    if (g_wanganServer.sin_port || strncmp(uri, "https://", 8))
        return;
    char host[128];
    const char *h = uri + 8;
    size_t n = strcspn(h, ":/");
    if (!n || n >= sizeof host)
        return;
    memcpy(host, h, n);
    host[n] = 0;
    int port = h[n] == ':' ? atoi(h + n + 1) : 443;
    ADDRINFOA hints = {}, *res = NULL;
    hints.ai_family = AF_INET;
    if (getaddrinfo(host, NULL, &hints, &res) || !res)
    {
        wl_log("namco: the game server %s not found: the terminal's relay left as it is", host);
        return;
    }
    sockaddr_in a = *(const sockaddr_in *)res->ai_addr;
    freeaddrinfo(res);
    a.sin_port = htons((u_short)port);
    g_wanganServer = a;
    g_terminalServerComm = 1;
    const unsigned char *b = (const unsigned char *)&a.sin_addr;
    wl_log("namco: the game server %s (%u.%u.%u.%u:%d): the terminal's relay (192.168.92.20:50765) made to it", uri, b[0], b[1], b[2], b[3], port);
}

// Online, the game server before AMAuthd's uri was seen (the game may ask it otherwise than the 6):
// AUTH_SERVER on the Wangan port ([Game.wmmt5] SERVER_PORT, 9002, ArcServer's wangan.yaml)
static int wangan_online(void);
static void wangan_server_fallback(void)
{
    if (!wangan_online())
        return;
    char port[16] = "";
    wl_game_option("SERVER_PORT", port, sizeof port);
    char uri[128];
    snprintf(uri, sizeof uri, "https://%s:%d", auth_server(), atoi(port) > 0 ? atoi(port) : 9002);
    wl_log("namco: no game server's uri from AMAuthd yet: %s taken", uri);
    wangan_server_uri(uri);
}

typedef BOOL(PASCAL *WlConnectEx)(SOCKET, const sockaddr *, int, PVOID, DWORD, LPDWORD, LPOVERLAPPED);
static WlConnectEx g_connectEx;
static BOOL PASCAL wangan_ConnectEx(SOCKET s, const sockaddr *to, int len, PVOID data, DWORD size, LPDWORD sent, LPOVERLAPPED ov)
{
    // The arcade's terminal relays the cabinet's connections to the game server (sys::net::Proxy: TCP
    // to 192.168.92.20:50765, TLS from end to end): without a terminal, made to the server itself
    sockaddr_in redirect;
    if (to && to->sa_family == AF_INET && ((const sockaddr_in *)to)->sin_port == htons(50765) &&
        ((const sockaddr_in *)to)->sin_addr.s_addr == htonl(0xC0A85C14) && !g_wanganServer.sin_port)
        wangan_server_fallback();
    if (to && to->sa_family == AF_INET && ((const sockaddr_in *)to)->sin_port == htons(50765) &&
        ((const sockaddr_in *)to)->sin_addr.s_addr == htonl(0xC0A85C14) && g_wanganServer.sin_port)
    {
        redirect = g_wanganServer;
        to = (const sockaddr *)&redirect;
        len = sizeof redirect;
    }
    BOOL ok = g_connectEx(s, to, len, data, size, sent, ov);
    int err = ok ? 0 : WSAGetLastError();
    static LONG logged;
    if (to && to->sa_family == AF_INET && InterlockedIncrement(&logged) <= 20)
    {
        const sockaddr_in *a = (const sockaddr_in *)to;
        const unsigned char *b = (const unsigned char *)&a->sin_addr;
        wl_log("namco: ConnectEx %u.%u.%u.%u:%u -> %s %d", b[0], b[1], b[2], b[3], ntohs(a->sin_port), ok ? "ok" : "error", err);
    }
    if (!ok)
        WSASetLastError(err);
    return ok;
}

// The 5's connection to the terminal's relay: connect (the 5 DX+'s and the 6's: ConnectEx, above),
// made to the server the same way (refused otherwise: E0554 Certificate error, E0522 at its boot)
static int(WSAAPI *owangan_connect)(SOCKET, const sockaddr *, int);
static int WSAAPI wangan_connect(SOCKET s, const sockaddr *to, int len)
{
    int relay = to && to->sa_family == AF_INET && len >= (int)sizeof(sockaddr_in) && ((const sockaddr_in *)to)->sin_port == htons(50765) &&
                ((const sockaddr_in *)to)->sin_addr.s_addr == htonl(0xC0A85C14);
    if (relay && !g_wanganServer.sin_port)
        wangan_server_fallback();
    // Called from here, windowsloader's connect no longer sees the game as its caller: its UDP probe
    // (the game's address, the cabinet's card's: E0504 IP Address error without it) asked here
    if (!relay && wl_system_udp_probe((UINT_PTR)s, to, len))
        return 0;
    if (!relay || !g_wanganServer.sin_port)
        return owangan_connect(s, to, len);
    sockaddr_in redirect = g_wanganServer;
    int r = owangan_connect(s, (const sockaddr *)&redirect, sizeof redirect);
    int err = r ? WSAGetLastError() : 0;
    static LONG logged;
    if (InterlockedIncrement(&logged) <= 20)
    {
        const unsigned char *b = (const unsigned char *)&redirect.sin_addr;
        wl_log("namco: connect to the terminal's relay made to %u.%u.%u.%u:%u -> %d %d", b[0], b[1], b[2], b[3], ntohs(redirect.sin_port), r, err);
    }
    if (r)
        WSASetLastError(err);
    return r;
}

static int(WSAAPI *owangan_WSAIoctl)(SOCKET, DWORD, LPVOID, DWORD, LPVOID, DWORD, LPDWORD, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
static int WSAAPI wangan_WSAIoctl(SOCKET s, DWORD code, LPVOID in, DWORD inSize, LPVOID out, DWORD outSize, LPDWORD returned, LPWSAOVERLAPPED ov,
                                  LPWSAOVERLAPPED_COMPLETION_ROUTINE done)
{
    int r = owangan_WSAIoctl(s, code, in, inSize, out, outSize, returned, ov, done);
    static const GUID connectEx = {0x25a207b9, 0xddf3, 0x4660, {0x8e, 0xe9, 0x76, 0xe5, 0x8c, 0x74, 0x06, 0x3e}};
    if (!r && code == 0xC8000006 /* SIO_GET_EXTENSION_FUNCTION_POINTER */ && in && inSize >= sizeof(GUID) && !memcmp(in, &connectEx, sizeof(GUID)) &&
        out && outSize >= sizeof(void *) && *(void **)out)
    {
        if (*(void **)out != (void *)wangan_ConnectEx)
            g_connectEx = *(WlConnectEx *)out;
        *(void **)out = (void *)wangan_ConnectEx;
    }
    return r;
}

static int WSAAPI wangan_getaddrinfo(PCSTR node, PCSTR service, const ADDRINFOA *hints, PADDRINFOA *result)
{
    int r = ogetaddrinfo(node, service, hints, result);
    static char seen[16][64];
    static int seenCount;
    int known = 0;
    for (int i = 0; i < seenCount; i++)
        known |= node && !strcmp(seen[i], node);
    if (!known && seenCount < 16)
    {
        snprintf(seen[seenCount++], sizeof seen[0], "%s", node ? node : "");
        wl_log("namco: getaddrinfo \"%s\" \"%s\" -> %d", node ? node : "", service ? service : "", r);
    }
    return r;
}

// Wangan Midnight 6 offline: its checks of the network's authentication and game server passed, as
// OpenParrot does. Online (AUTH_SERVER) they are undone with the settings: AMAuthd and the server
// (ArcServer) answer them
static const struct
{
    DWORD at;
    unsigned char was[3], made[3];
    int size;
    const char *what;
} g_wm6Offline[] = {
    // CERTIFICATE CHECK (its ALL.Net, Mucha, absent): the state the terminal's complete step compares
    // with 2 (+0x718) is set 2 instead of 0 when the auth's state is none of its three (jmp over
    // that mov made nops, +0x690876)
    {0x690876, {0xEB, 0x22}, {0x90, 0x90}, 2, "the certificate check taken as passed"},
    // Then GAME SERVER CONNECT CHECK (state +0x798): it waits for the game server's answer (message
    // 0xe, 3 or 4) from the ALL.Net auth, which E0516 "ALL.Net AUTH ERROR" never sends, or for its
    // object at +0x790 to be done: the step goes on (jne made jmp, +0x6a0df3)
    {0x6A0DF3, {0x75, 0x0D}, {0xEB, 0x0D}, 2, "the game server's check left"},
    // E0552 "OFFLINE UPTIME ERROR": 36 h (0x1fa40 s) since the last authentication, which never
    // comes: the limit taken as not reached (jl made jmp, +0x6916bd), as for Mario Kart DX's
    {0x6916BD, {0x7C, 0x41}, {0xEB, 0x41}, 2, "the offline uptime's limit not reached"},
    // Its warning an hour before (35 h, +0x68f6a0): "Please connect this unit to the network. The
    // Game will shutdown shortly." over the whole game; never due (setge al made xor al, al)
    {0x68F6D0, {0x0F, 0x9D, 0xC0}, {0x32, 0xC0, 0x90}, 3, "the offline uptime's warning not shown"},
};
static int g_wanganOnlineGame; // Wangan 6, 5 and 5 DX+ (online with AUTH_SERVER)
static void wangan5_online_settings(unsigned char *exe);

static int wangan_online(void)
{
    return g_wanganOnlineGame && auth_server()[0] != 0;
}

static void wangan_online_settings(void)
{
    if (!wangan_online())
        return;
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    for (int i = 0; g_wanganOnlineGame == 6 && i < (int)(sizeof g_wm6Offline / sizeof g_wm6Offline[0]); i++)
    {
        // Online too, GAME SERVER CONNECT CHECK's object (+0x790) is never done after the server's
        // register_system_info and place_list answered (what it waits for not found yet): left
        if (g_wm6Offline[i].at == 0x6A0DF3)
            continue;
        char what[160];
        snprintf(what, sizeof what, "online: undone, %s", g_wm6Offline[i].what);
        wl_patch_code(exe + g_wm6Offline[i].at, g_wm6Offline[i].made, g_wm6Offline[i].was, g_wm6Offline[i].size, what);
    }
    if (g_wanganOnlineGame == 5)
        wangan5_online_settings(exe);
    // Its game server, ALL.Net's uri (OpenSSL on the game's own sockets): reachable
    IN_ADDR a;
    if (inet_pton(AF_INET, auth_server(), &a) == 1)
        wl_system_allow_address(a.s_addr, "Wangan Midnight's server (AUTH_SERVER)");
    else
        wl_log("namco: AUTH_SERVER \"%s\" is not an address: give the server's IP", auth_server());
    wl_log("game: Wangan Midnight online, ALL.Net and its game server at %s (AMAuthd to be started from AMCUS)", auth_server());
}

// The Wangan Midnight Maximum Tune versions: what differs between them. Their boards, the key's
// memory, the terminal's packets and the game's network are the same (above). The places were
// found by OpenParrot's patterns and the 5's code around them; the IDs are OpenParrot's
struct Wangan
{
    const char *name, *title;
    const char *keyLibrary;     // the key's library the game imports
    const char *cabinetId;      // in the key: its first four digits the game's (E1911 otherwise)
    const char *terminalSerial; // in the terminal's packets (E2403, TERMINAL UNIT LINK NG otherwise)
    DWORD keyCheck;             // mov r12b / sil, 1: the key's ID check's error flag (made 0)
    unsigned char keySet[3];
    DWORD terminalJump; // the terminal's link: its waiting step's jmp, sent to its complete step
    unsigned char toEnd[5], toComplete[5];
    DWORD readByte; // setting.lua's reader of a byte (mPcbId's: the reader, the byte, its name)
    // Online (5 and 5 DX+): setting.lua's reader of a flag (mIcCardRw's, as the byte's), and the
    // Banapass reader's library, bngrw 1.3.7 built into the program (6: bngrw.dll), its functions
    // in the order of g_bngStatic: Init, Fin, IsCmdExec, ReqCancel, ReqWaitTouch, ReqSendUrlTo,
    // ReqLed, ReqBeep, ReqAction, Attach (found by the calls of device::IcCard's methods, each
    // before its log line)
    DWORD readBool;
    DWORD bng[10];
    // The game's software revision, which the terminal's packets must carry (g_terminalRevisionAt;
    // its getter called by the terminal's waiting step, before the jump above)
    DWORD revisionAt;
    // Online: GAME SERVER CONNECT CHECK, as the 6's (g_wm6Offline's +0x6a0df3): it waits for the
    // game server's answer from the ALL.Net auth (message 3 or 4), which never comes, or for its
    // object to be done; its jne over the wait made jmp, the server's answers given
    DWORD serverCheck;
};

static const Wangan g_wangans[] = {
    // State +0x660: waiting +0x58e705, complete +0x58e694 (OpenParrot does it for WMMT6R, the same
    // transition and offsets); the key's ID check compares with 2722 at +0x71ae4d
    {"wmmt5", "Wangan Midnight Maximum Tune 5", "hasp_windows_x64_109906.dll", "272213990002", "272211990002", 0x58C6CA, {0x41, 0xB4, 0x01},
     0x58E70F, {0xE9, 0x76, 0x06, 0x00, 0x00}, {0xE9, 0x80, 0xFF, 0xFF, 0xFF}, 0x94F5A0, 0x94F280,
     {0xACB3A0, 0xACB430, 0xACB500, 0xACB570, 0xACB640, 0xACB750, 0xACBA00, 0xACBAF0, 0xACBBF0, 0xACBCE0}, 0x1948DBC, 0x58E750},
    // Its object's fields 0xf0 further (state +0x750): waiting +0x708685, complete +0x708809; 2783
    // compared at +0x89db0d
    {"wmmt5dxp", "Wangan Midnight Maximum Tune 5 DX+", "hasp_windows_x64_106482.dll", "278313042069", "278311042069", 0x706354,
     {0x40, 0xB6, 0x01}, 0x708691, {0xE9, 0x9D, 0x0C, 0x00, 0x00}, {0xE9, 0x73, 0x01, 0x00, 0x00}, 0xAFE320, 0xAFE000,
     {0xCA7F80, 0xCA8010, 0xCA80E0, 0xCA8150, 0xCA8220, 0xCA8330, 0xCA85E0, 0xCA86D0, 0xCA87D0, 0xCA88C0}, 0x1F7D28C, 0x7088AD},
    // State +0x738: waiting +0x6a0c7c, complete +0x6a0d5c; 2808 compared at +0x8bbbc2
    {"wmmt6", "Wangan Midnight Maximum Tune 6", "hasp_windows_x64_28756.dll", "280813990002", "280811990002", 0x69E928, {0x41, 0xB4, 0x01},
     0x6A0C86, {0xE9, 0x4E, 0x0B, 0x00, 0x00}, {0xE9, 0xD1, 0x00, 0x00, 0x00}, 0xAFB5A0, 0, {0}, 0x1E18114, 0},
};

static const char *wangan_cabinet_id(const char *name)
{
    for (size_t i = 0; i < sizeof g_wangans / sizeof g_wangans[0]; i++)
        if (!strcmp(g_wangans[i].name, name))
            return g_wangans[i].cabinetId;
    return "";
}

// ------------------------------------------------------------------------------
// Wangan Midnight 5 and 5 DX+ online ([Game.wmmt5] AUTH_SERVER): AMAuthd's IAuth as the 6's (AMAuthd
// started beside it, from AMCUS: the 5 DX+'s, the same program, for the 5 which has none), the game
// server's connections through the terminal made to the server (wangan_ConnectEx), and the Banapass
// card. The card reader is the 6's (bngrw), but built into the program (device::IcCard calls its
// functions, at the places of g_wangans): those functions are windowsloader's bng_* (above), the
// emulated card (Insert, BANAPASS_ACCESS_CODE) or the PC's reader (CARD_READER). The game uses it
// only when setting.lua says it has one (mIcCardRw, 0 in the copies): read as 1 when online; the
// card dispenser (mIcCardVender, 1 in the 5's) read as none.
// Offline (no AUTH_SERVER) nothing of this is done: the game as before.
// ------------------------------------------------------------------------------

static const Wangan *g_wangan; // the version running

static void(__fastcall *oread_bool)(void *, unsigned char *, const char *);
static void __fastcall wangan_read_bool(void *reader, unsigned char *value, const char *name)
{
    oread_bool(reader, value, name);
    if (!value || !name || !wangan_online())
        return;
    if (!strcmp(name, "mIcCardVender"))
    {
        // The Banapass card dispenser: none here (the 5's setting.lua says one, E2301 at boot)
        static volatile LONG vlogged;
        if (*value && !InterlockedExchange(&vlogged, 1))
            wl_log("namco: online: no Banapass card dispenser (setting.lua's mIcCardVender %d read as 0)", *value);
        *value = 0;
        return;
    }
    if (strcmp(name, "mIcCardRw"))
        return;
    unsigned char was = *value;
    *value = 1;
    static volatile LONG logged;
    if (!InterlockedExchange(&logged, 1))
        wl_log("namco: online: the Banapass reader taken as present (setting.lua's mIcCardRw %d read as 1)", was);
}

static void wangan5_online_settings(unsigned char *exe)
{
    const Wangan *w = g_wangan;
    if (!w || !w->readBool)
        return;
    char amcus[MAX_PATH] = "";
    wl_game_option("AMCUS", amcus, sizeof amcus);
    if (!amcus[0])
    {
        // Empty: the 5 DX+'s AMCUS beside the game's folder (wmmt5dxp\AMCUS), when the game has none
        char self[MAX_PATH], own[MAX_PATH + 32];
        DWORD sn = GetModuleFileNameA(NULL, self, MAX_PATH);
        char *s1 = sn && sn < MAX_PATH ? strrchr(self, '\\') : NULL;
        if (s1)
        {
            *s1 = 0;
            snprintf(own, sizeof own, "%s\\AMCUS\\iauthdll.dll", self);
            char *s2 = strrchr(self, '\\');
            if (s2 && GetFileAttributesA(own) == INVALID_FILE_ATTRIBUTES)
            {
                snprintf(amcus, sizeof amcus, "%.*s\\wmmt5dxp\\AMCUS", (int)(s2 - self), self);
                snprintf(own, sizeof own, "%s\\iauthdll.dll", amcus);
                if (GetFileAttributesA(own) == INVALID_FILE_ATTRIBUTES)
                    amcus[0] = 0;
            }
        }
    }
    if (amcus[0])
    {
        MultiByteToWideChar(CP_ACP, 0, amcus, -1, g_authProxyDir, MAX_PATH);
        wl_log("namco: online: AMAuthd's IAuth proxy taken from %s when the game has none", amcus);
    }
    // The server's certificate: the game's TLS checks it against data_jp\network\certs\
    // v388-ca-cert.pem (the closing of its connection after the server's hello, E0553 Inconsistent
    // server error). The server's is the 6's (its copy's own CA and key: the 5's key has a password),
    // so the 5 is given the 6's file: SERVER_CA, else the wmmt6 folder beside the game's
    char ca[MAX_PATH] = "", dir[MAX_PATH], from[MAX_PATH + 64];
    wl_game_option("SERVER_CA", ca, sizeof ca);
    DWORD dn = GetModuleFileNameA(NULL, dir, MAX_PATH);
    char *slash = dn && dn < MAX_PATH ? strrchr(dir, '\\') : NULL;
    if (slash)
        *slash = 0;
    if (!ca[0] && slash)
    {
        char *up = strrchr(dir, '\\');
        if (up)
        {
            snprintf(ca, sizeof ca, "%.*s\\wmmt6\\data_jp\\network\\certs\\v388-ca-cert.pem", (int)(up - dir), dir);
            if (GetFileAttributesA(ca) == INVALID_FILE_ATTRIBUTES)
                ca[0] = 0;
        }
    }
    if (ca[0] && GetFileAttributesA(ca) != INVALID_FILE_ATTRIBUTES)
    {
        // The game's sim:data\ is data_jp\ (5 DX+) or data\ (the 5, its own copy of the files there)
        static const char *const names[] = {"data_jp\\network\\certs\\v388-ca-cert.pem", "data\\network\\certs\\v388-ca-cert.pem"};
        for (const char *name : names)
        {
            wl_files_redirect(name, ca);
            snprintf(from, sizeof from, ".\\%s", name);
            wl_files_redirect(from, ca);
            if (slash)
            {
                snprintf(from, sizeof from, "%s\\%s", dir, name);
                wl_files_redirect(from, ca);
            }
        }
        wl_log("namco: online: the server's certificate checked against %s", ca);
    }
    // The 5's own certificate in data\network (terminal.wm4, expired since 2015: E0554 Certificate
    // error at boot, the server never asked): data_jp\network's, the same with a later date (2037)
    if (slash)
    {
        static const char *const own[] = {"network\\certs\\terminal-cert_v388.pem", "network\\private\\terminal-key_v388.pem"};
        char to[MAX_PATH + 64];
        for (const char *name : own)
        {
            snprintf(from, sizeof from, "%s\\data\\%s", dir, name);
            snprintf(to, sizeof to, "%s\\data_jp\\%s", dir, name);
            if (GetFileAttributesA(from) == INVALID_FILE_ATTRIBUTES || GetFileAttributesA(to) == INVALID_FILE_ATTRIBUTES)
                continue;
            wl_files_redirect(from, to);
            char rel[MAX_PATH];
            snprintf(rel, sizeof rel, "data\\%s", name);
            wl_files_redirect(rel, to);
            snprintf(rel, sizeof rel, ".\\data\\%s", name);
            wl_files_redirect(rel, to);
            wl_log("namco: online: the game's own %s taken from data_jp (data's has expired)", name);
        }
    }
    else
        wl_log("namco: online: the server's certificate checked against the game's own CA (SERVER_CA \"%s\" not found): its "
               "connections refused unless the server has a certificate of that CA",
               ca);
    if (w->serverCheck)
    {
        static const unsigned char was[2] = {0x75, 0x0D}, made[2] = {0xEB, 0x0D};
        wl_patch_code(exe + w->serverCheck, was, made, 2, "online: the game server's check left (GAME SERVER CONNECT CHECK)");
    }
    static const unsigned char start[3] = {0x4D, 0x85, 0xC0}; // test r8, r8
    if (!memcmp(exe + w->readBool, start, 3))
        wl_hook_code(exe + w->readBool, (void *)wangan_read_bool, (void **)&oread_bool, "online: setting.lua's flags read (mIcCardRw)");
    else
        wl_log("namco: online: setting.lua's flag reader not found: the card reader as setting.lua says (mIcCardRw)");
    // Each function's first bytes, the same in both versions
    static const struct
    {
        void *fn;
        unsigned char start[4];
        const char *what;
    } bng[10] = {
        {(void *)bng_init, {0x48, 0x83, 0xEC, 0x28}, "online: bngrw's Init (the Banapass reader)"},
        {(void *)bng_fin, {0x48, 0x83, 0xEC, 0x28}, "online: bngrw's Fin"},
        {(void *)bng_is_cmd_exec, {0x40, 0x57, 0x48, 0x83}, "online: bngrw's IsCmdExec"},
        {(void *)bng_cancel, {0x40, 0x53, 0x48, 0x83}, "online: bngrw's ReqCancel"},
        {(void *)bng_wait_touch, {0x48, 0x89, 0x6C, 0x24}, "online: bngrw's ReqWaitTouch (the card)"},
        {(void *)bng_send_url, {0x89, 0x4C, 0x24, 0x08}, "online: bngrw's ReqSendUrlTo"},
        {(void *)bng_request, {0x48, 0x89, 0x6C, 0x24}, "online: bngrw's ReqLed"},
        {(void *)bng_request, {0x48, 0x89, 0x6C, 0x24}, "online: bngrw's ReqBeep"},
        {(void *)bng_action, {0x48, 0x89, 0x6C, 0x24}, "online: bngrw's ReqAction"},
        {(void *)bng_attach, {0x40, 0x55, 0x57, 0x41}, "online: bngrw's Attach"},
    };
    static void *original[10];
    int n = 0;
    for (int i = 0; i < 10; i++)
        if (w->bng[i] && !memcmp(exe + w->bng[i], bng[i].start, 4))
            n += wl_hook_code(exe + w->bng[i], bng[i].fn, &original[i], bng[i].what) ? 1 : 0;
    wl_log("namco: online: the Banapass reader's library, %d of its 10 functions windowsloader's%s", n, n == 10 ? "" : " (the program is not the one known)");
    g_cardInput = &g_wmmt5Inputs[W_CARD];
}

// The dongle's ID of v1.05 and v1.06.35, as JVSEmuMK.dll gives it: its function (the device in eax,
// no argument on the stack) returns the device's text at +0x36 or NULL, read as the ID by its callers
#if defined(_M_IX86)
static void *g_keySerialOriginal;

static void *__cdecl key_serial_write(void *text)
{
    static const wchar_t serial[] = L"271013\0" L"023010";
    if (!text)
        return (void *)serial;
    memcpy(text, serial, 26);
    return text;
}

__declspec(naked) static void key_serial_hook(void)
{
    __asm {
        call dword ptr [g_keySerialOriginal] // eax still the device
        push eax
        call key_serial_write
        add esp, 4
        ret
    }
}

static void key_serial_patch(unsigned char *function, const char *what)
{
    wl_hook_code(function, (void *)key_serial_hook, &g_keySerialOriginal, what);
}
#else
static void key_serial_patch(unsigned char *, const char *) // the game is 32 bits
{
}
#endif

int wl_game_namco(const wchar_t *exePath, const char **name, const char **title)
{
    const wchar_t *base = wcsrchr(exePath, L'\\');
    base = base ? base + 1 : exePath;
    wchar_t dir[MAX_PATH];
    wcsncpy_s(dir, MAX_PATH, exePath, base - exePath);
    if (!_wcsicmp(base, L"AMAuthd.exe"))
        return amauthd_start(dir, name, title);
    int wmmt5 = !_wcsicmp(base, L"wmn5r.exe"), wmmt6 = !_wcsicmp(base, L"wmn6r.exe");
    if (!wmmt5 && !wmmt6 && _wcsicmp(base, L"MK_AGP3_FINAL.exe"))
        return 0;

    // Its drives F:\ and G:\ (system, bookkeeping, dongle data, test mode settings) are the copy's
    // F* and G* folders and files: F:\system\x is Fsystem\x, G:\boot_limit_N.bin Gboot_limit_N.bin.
    // Wangan 6: both in its TP folder, as OpenParrot keeps them (the copies have them there)
    char folder[MAX_PATH], to[MAX_PATH];
    WideCharToMultiByte(CP_ACP, 0, dir, -1, folder, sizeof folder, NULL, NULL);
    snprintf(to, sizeof to, wmmt6 ? "%sTP\\" : "%sF", folder);
    wl_files_redirect_prefix("F:\\", to);
    snprintf(to, sizeof to, wmmt6 ? "%sTP\\" : "%sG", folder);
    wl_files_redirect_prefix("G:\\", to);

    if (wmmt5 || wmmt6)
    {
        // 5 DX+ (2016) has the same program's name as the 5, its own key's library beside it
        const Wangan *w = &g_wangans[wmmt6 ? 2 : exists(dir, L"hasp_windows_x64_106482.dll") ? 1 : 0];
        g_wangan = w;
        *name = w->name;
        *title = w->title;
        g_wanganReadByte = w->readByte;
        wl_log("game: %s (Namco System ES3X)", *title);
        // Its bookkeeping (F:\BK_*.bin, the copy's FBK_*.bin; 6: TP\BK_WM6_*.bin), which it stops
        // without ("bookkeep: file broken"): written even when the write folder cannot be (files.cpp)
        wl_files_temp_writes("*BK_*.bin");
        wl_game_set_boards("Controls on JVS board, Namco NA-JV Ver6.01, JVS 3.0 (COM3)", "Motor board: Namco motor board (COM1)");
        char probe[4];
        g_wmmt5Probe = GetEnvironmentVariableA("WL_WMMT5_PROBE", probe, sizeof probe) != 0;
        wl_inputs_set_table(g_wmmt5Inputs, g_wmmt5Probe ? W_COUNT : W_PROBE);
        g_steering = &g_wmmt5Inputs[W_STEERING];
        wl_jvs_register(&g_jvsWmmt5);
        wl_game_use_options(wmmt6 ? "wmmt6" : "wmmt5"); // 6: its Banapass card and reader too
        wl_game_option_hooks("HOLD_GEAR", hold_gear_apply, NULL);
        wl_game_on_settings(wmmt5_settings);
        InitializeCriticalSection(&g_motorLock);
        wl_vdev_register(&g_str3);
        wl_vdev_label("COM1", WL_N("Carte du moteur du volant"));
        wangan_dongle(w->keyLibrary, w->cabinetId);
        if (wmmt6)
        {
            g_cardInput = &g_wmmt5Inputs[W_CARD];
            bngrw_patch();
        }
        // E0505 "network: interface not found": the game looks for its card in the cabinets'
        // network, 192.168.92.0/24 (its addresses table, +0x18a7260: .254, .11, .20, .253)
        static const unsigned char mac[6] = {0x00, 0x18, 0xD8, 0x00, 0x00, 0x0B};
        wl_netenv_fake(0xC0A85C0B, 0xC0A85CFE, mac);
        // E1911 "USB DONGLE error2": the key's ID is compared with the cabinet's, given by its
        // "auth" COM class (not registered here: "auth: can't get instance(80040154)"); that one
        // empty is the error (+0x58c63a). The error's flag stays clear (mov r12b, 1 made 0, as
        // OpenParrot's WMMT5.cpp does; 5 DX+: mov sil, 1, the places found by OpenParrot's pattern)
        unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
        unsigned char clear[3];
        memcpy(clear, w->keySet, 3);
        clear[2] = 0;
        wl_patch_code(exe + w->keyCheck, w->keySet, clear, 3, "the key's ID left unchecked");
        // The arcade's terminal (above): its packets on port 50765, shown from its address. Without
        // it, E0505 "Network disconnection error" (+0x5814cc: the link's state 4, 35 s after boot)
        terminal_packets(w->terminalSerial); // its thread started with the settings (wangan_link_settings)
        if (w->revisionAt)
            g_terminalRevisionAt = (volatile int *)(exe + w->revisionAt);
        g_terminalFeature6 = !strcmp(w->name, "wmmt6");
        if (!wl_patch_iat((HMODULE)exe, "WS2_32.dll", "WSARecvFrom", (void *)terminal_WSARecvFrom, (void **)&oWSARecvFrom) ||
            !wl_patch_iat((HMODULE)exe, "KERNEL32.dll", "GetQueuedCompletionStatus", (void *)terminal_GetQueuedCompletionStatus,
                          (void **)&oGetQueuedCompletionStatus))
            wl_log("namco: WSARecvFrom or GetQueuedCompletionStatus not in the import table: the terminal's address left as it is");
        if (!wl_patch_iat((HMODULE)exe, "WS2_32.dll", "WSASendTo", (void *)cabinet_WSASendTo, (void **)&oWSASendTo))
            wl_log("namco: WSASendTo not in the import table: the game's packets may reach the network");
        wl_patch_iat((HMODULE)exe, "WS2_32.dll", "getaddrinfo", (void *)wangan_getaddrinfo, (void **)&ogetaddrinfo);
        wl_patch_iat((HMODULE)exe, "WS2_32.dll", "WSAIoctl", (void *)wangan_WSAIoctl, (void **)&owangan_WSAIoctl);
        if (!wl_patch_iat((HMODULE)exe, "WS2_32.dll", MAKEINTRESOURCEA(4), (void *)wangan_connect, (void **)&owangan_connect))
            wl_patch_iat((HMODULE)exe, "WS2_32.dll", "connect", (void *)wangan_connect, (void **)&owangan_connect);
        if (!wl_patch_iat((HMODULE)exe, "WS2_32.dll", MAKEINTRESOURCEA(21), (void *)wangan_setsockopt, (void **)&osetsockopt) && // by its number
            !wl_patch_iat((HMODULE)exe, "WS2_32.dll", "setsockopt", (void *)wangan_setsockopt, (void **)&osetsockopt))
            wl_log("namco: setsockopt not in the import table: a refused join of its group stops the game");
        // The boot check's terminal link: heard, the terminal still answers nothing (TERMINAL UNIT
        // LINK NG, the boot stopped at GAME SERVER CONNECT CHECK). Its "waiting" step's jump goes to
        // the "complete" step instead of the state machine's end, which came back to waiting forever
        wl_patch_code(exe + w->terminalJump, w->toEnd, w->toComplete, 5, "the terminal's link taken as complete");
        // Wangan 6 stopped on CERTIFICATE CHECK (its ALL.Net, Mucha, is not here): the state the
        // terminal's complete step compares with 2 (+0x718) is set 2 instead of 0 when the auth's
        // state is none of its three (jmp over that mov made nops, +0x690876, as OpenParrot does)
        if (wmmt6)
        {
            static const unsigned char je[2] = {0x74, 0x5C}, nops[2] = {0x90, 0x90};
            wl_patch_code(exe + 0xA131B3, je, nops, 2, "OpenParrot's cabinet nop (+0xa131b3)");
            for (int i = 0; i < (int)(sizeof g_wm6Offline / sizeof g_wm6Offline[0]); i++)
                wl_patch_code(exe + g_wm6Offline[i].at, g_wm6Offline[i].was, g_wm6Offline[i].made, g_wm6Offline[i].size, g_wm6Offline[i].what);
            // Online ([Game.wmmt6] AUTH_SERVER): AMAuthd's IAuth, as Mario Kart DX's (AMAuthd started
            // beside it from AMCUS, under windowsloader), and those changes undone with the settings
            g_wanganOnlineGame = 6;
            g_authWanted = wangan_online;
            InitializeCriticalSection(&g_authLock);
            auth_build_vtbl();
            if (!wl_patch_iat((HMODULE)exe, "ole32.dll", "CoCreateInstance", (void *)mkdx_CoCreateInstance, (void **)&omkdx_CoCreateInstance))
                wl_log("namco: CoCreateInstance not in the import table: Wangan 6 stays offline");
        }
        else
        {
            // 5 and 5 DX+ online ([Game.wmmt5] AUTH_SERVER): AMAuthd's IAuth as the 6's, the rest with
            // the settings (wangan5_online_settings); offline, nothing changes
            g_wanganOnlineGame = 5;
            g_authWanted = wangan_online;
            InitializeCriticalSection(&g_authLock);
            auth_build_vtbl();
            if (!wl_patch_iat((HMODULE)exe, "ole32.dll", "CoCreateInstance", (void *)mkdx_CoCreateInstance, (void **)&omkdx_CoCreateInstance))
                wl_log("namco: CoCreateInstance not in the import table: Wangan 5 stays offline");
        }
        return 1;
    }
    // The version by the program's build date: each one's code changes are at its own places.
    // v1.05 (1.05.21, 8 November 2016) has no bngrw.dll, as v1.10, and is never given v1.10's
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    DWORD built = ((IMAGE_NT_HEADERS *)(exe + ((IMAGE_DOS_HEADER *)exe)->e_lfanew))->FileHeader.TimeDateStamp;
    int v118 = built == 0x5FB222AA, v110 = built == 0x55A38B64, v105 = built == 0x582179A8;
    // v1.06 has two builds with their own places: v1.06.35 (the copy, stamp of 1 August 2022) and
    // the USA one of 17 November 2016 (Nono's, not tried here)
    int v10635 = built == 0x62E76DA6, v106usa = built == 0x582D5E48;
    int v106 = v10635 || v106usa;
    g_brakeSwitch = v105 || v106;
    *name = "mkdx";
    *title = "Mario Kart Arcade GP DX";
    if (v118 || v110 || v105 || v106)
        wl_log("game: %s %s (Namco System ES3)", *title, v118 ? "v1.18" : v110 ? "v1.10" : v105 ? "v1.05" : v10635 ? "v1.06.35" : "v1.06 (USA)");
    else
        wl_log("game: %s, unknown version (program built 0x%08lX): only v1.05, v1.06, v1.10 and v1.18 are known, their code changes "
               "(the security key, the network authentication, the offline limit) not made, the game may stop on an error",
               *title, (unsigned long)built);
    wl_game_set_boards("Controls on JVS board, Namco NA-JV Ver6.01, JVS 3.0 (COM3)",
                       "Motor board: Namco motor board (COM1, 19200 bauds: position servo with spring, damper, vibration)");
    wl_inputs_set_table(g_inputs, IN_COUNT);
    wl_vdinput_register(&g_wheel);
    wl_jvs_register(&g_jvs);
    namco_leds_declare();
    InitializeCriticalSection(&g_motorLock);
    wl_vdev_register(&g_com1);
    wl_vdev_label("COM1", WL_N("Carte du moteur du volant"));

    // ShareK's client not started: je to the function's end made a jmp (nop; jmp rel32). The exe
    // moves (ASLR): addresses from its base
    static const unsigned char je[2] = {0x0F, 0x84}, jmp[2] = {0x90, 0xE9};
    if (v118)
    {
        g_mkdxExe = exe;
        wl_patch_code(exe + 0x7E80D, je, jmp, 2, "ShareK's client not started (its COM class is not registered)");
        bngrw_patch();
        InitializeCriticalSection(&g_authLock);
        auth_build_vtbl();
        wl_patch_iat((HMODULE)exe, "ole32.dll", "CoCreateInstance", (void *)mkdx_CoCreateInstance, (void **)&omkdx_CoCreateInstance);
#ifndef _WIN64
        wl_hook_code(exe + 0x468D60, (void *)mkdx_log_write, &omkdx_log_write, "the game's log (copied to windowsloader's)");
        wl_hook_code(exe + 0x61EE0, (void *)mkdx_netcheck, &omkdx_netcheck, "the ALL.Net check's state (logged)");
#endif
        // Online, the boot check's UPDATE CHECK stayed on CHECKING: its sub-steps wait on AMAuthd's
        // updater, whose Mucha downloads never come, timed out after 2 minutes and started again.
        // Offline, its first step leaves the update check at once: the auth object's test
        // (+0x15c0, true without the object) answers true at that one place (call +0x15c0 made
        // mov al, 1; add esp, 4: the function cleans its argument), as without the object
        static const unsigned char call15c0[5] = {0xE8, 0x3C, 0xB9, 0xF9, 0xFF}, skip[5] = {0xB0, 0x01, 0x83, 0xC4, 0x04};
        wl_patch_code(exe + 0x65C7F, call15c0, skip, 5, "the update check left (no updates on this server)");
    }
    // The boot check's link step looks for the other cabinets by broadcast on UDP 20199: alone, the
    // cabinet hears itself (nothing leaves the PC); linked, its packets go to the other cabinets
    wl_system_loopback_broadcast(1);
    if (v105 || v106)
    {
        wl_game_use_options("mkdx105");
        wl_camera_options();
        wl_files_read_filter("testmode_*.bin", mkdx_settings_read);
    }
    else
    {
        wl_game_use_options("mkdx");
        wl_camera_options();
    }
    wl_game_on_settings(mkdx_settings);
    if (!patch_ws2((HMODULE)exe, 2, "bind", (void *)link_bind, (void **)&olink_bind) ||
        !patch_ws2((HMODULE)exe, 20, "sendto", (void *)link_sendto, (void **)&olink_sendto) ||
        !patch_ws2((HMODULE)exe, 17, "recvfrom", (void *)link_recvfrom, (void **)&olink_recvfrom))
        wl_log("namco: bind, sendto or recvfrom not in the import table: no link");
    // Its RGB32 frames read as R, G, B (the photo screen's colours, emulated camera)
    wl_mfcamera_patch((HMODULE)exe, 1);
    void *was;
    wl_patch_iat((HMODULE)exe, "KERNEL32.dll", "CreateMutexA", (void *)link_CreateMutexA, (void **)&olink_CreateMutexA);
    wl_patch_iat((HMODULE)exe, "KERNEL32.dll", "CreateMutexW", (void *)link_CreateMutexW, (void **)&olink_CreateMutexW);
    if (wl_patch_iat((HMODULE)exe, "WS2_32.dll", "WSAIoctl", (void *)cabinet_WSAIoctl, (void **)&oWSAIoctl) &&
        wl_patch_iat((HMODULE)exe, "IPHLPAPI.DLL", "GetAdaptersInfo", (void *)cabinet_GetAdaptersInfo, &was))
        wl_log("game: the cabinets' network shown to the game (192.168.112.11, gateway 192.168.112.1)");
    wl_patch_iat((HMODULE)exe, "IPHLPAPI.DLL", "DeleteIpForwardEntry", (void *)cabinet_route, &was);
    wl_patch_iat((HMODULE)exe, "IPHLPAPI.DLL", "SetIpForwardEntry", (void *)cabinet_route, &was);
    wl_patch_iat((HMODULE)exe, "IPHLPAPI.DLL", "IcmpSendEcho", (void *)cabinet_IcmpSendEcho, &was);
    if (v118) // its ALL.Net check's traceroute to 10.69.69.254 (45 s of time-outs): one hop, at once
        wl_patch_iat((HMODULE)exe, "IPHLPAPI.DLL", "GetRTTAndHopCount", (void *)amauth_GetRTTAndHopCount, &was);
    // Its own lookups of the shop's router (tenporouter.loc...), as AMAuthd's: found without a hosts file
    if (!wl_patch_iat((HMODULE)exe, "WS2_32.dll", "getaddrinfo", (void *)amauth_getaddrinfo, (void **)&oamauth_getaddrinfo))
        wl_log("namco: getaddrinfo not in the import table: the shop's router left to the PC's DNS");
    patch_ws2((HMODULE)exe, 52, "gethostbyname", (void *)game_gethostbyname, (void **)&ogame_gethostbyname);
    if (v118)
    {
        wl_hook_code(exe + 0x4B17B0, (void *)cabinet_key, &was, "the cabinet's security key (MK_AGP3_FINAL.exe+0x4b17b0)");
        wl_hook_code(exe + 0x62E60, (void *)cabinet_auth_recent, &was, "the network authentication's age (MK_AGP3_FINAL.exe+0x62e60)");
        wl_hook_code(exe + 0x68430, (void *)cabinet_offline_limit, &was, "the offline time limit (MK_AGP3_FINAL.exe+0x68430)");
    }
    else if (v105)
    {
        // The launcher starts a copy marked large address aware (its needs_large_address)
        if (!(((IMAGE_NT_HEADERS *)(exe + ((IMAGE_DOS_HEADER *)exe)->e_lfanew))->FileHeader.Characteristics & IMAGE_FILE_LARGE_ADDRESS_AWARE))
            wl_log("namco: v1.05 limited to 2 GB: its title's textures may never load (a black screen after the attract, the item button not read)");
        // Not the USB key of v1.10 and v1.18 (no interface GUID) but v1.06's Sentinel HASP. The first use
        // of "last_auth.bin" (its 56 bytes read, a stdcall of one argument), as v1.18's +0x62e60
        wl_hook_code(exe + 0x6A180, (void *)cabinet_auth_recent, &was, "the network authentication's age (MK_AGP3_FINAL.exe+0x6a180, v1.05)");
        // E19-10 "USB DONGLE ERROR1": v1.06's dongle check, at its own places (as JVSEmuMK.dll writes them)
        static const unsigned char jne[2] = {0x0F, 0x85}, jeLong[2] = {0x0F, 0x84}, jneShort[1] = {0x75}, jmpShort[1] = {0xEB};
        wl_patch_code(exe + 0x1EF639, jne, jeLong, 2, "the dongle's answer not required (v1.05)");
        wl_patch_code(exe + 0x1F81E3, jneShort, jmpShort, 1, "the dongle's deeper check passed (v1.05)");
        key_serial_patch(exe + 0x1F7070, "the dongle's ID (MK_AGP3_FINAL.exe+0x1f7070, v1.05)");
        // E19-10 in its test menu: error 0x52, its HASP login failing (+0x1f38e9). As in v1.06.35 the
        // failure stays remembered (mov [device + 0x110], 0x52), not raised: on to the function's end
        static const unsigned char raise[20] = {0x8B, 0x36, 0x33, 0xC0, 0x8D, 0x4E, 0x3C, 0xBF, 0x52, 0x00,
                                                0x00, 0x00, 0x39, 0x39, 0x0F, 0x84, 0xD1, 0x08, 0x00, 0x00};
        static const unsigned char remembered[20] = {0x8B, 0x44, 0x24, 0x14, 0xC7, 0x80, 0x10, 0x01, 0x00, 0x00,
                                                     0x52, 0x00, 0x00, 0x00, 0xE9, 0xE2, 0x08, 0x00, 0x00, 0x90};
        wl_patch_code(exe + 0x1F38F6, raise, remembered, 20, "the dongle's login error not raised (v1.05)");
        InitializeCriticalSection(&g_nfcLock);
        wl_vdev_register(&g_com4);
        wl_vdev_label("COM4", WL_N("Lecteur de cartes"));
    }
    else if (v106)
    {
        // Its dongle check: the status taken as answered (jne made je after "cmp eax, 3"), the deeper
        // check passed (jne made jmp). Nono's patch; v1.06.35's places as JVSEmuMK.dll writes them
        static const unsigned char jne[2] = {0x0F, 0x85}, jeLong[2] = {0x0F, 0x84}, jneShort[1] = {0x75}, jmpShort[1] = {0xEB};
        wl_patch_code(exe + (v10635 ? 0x1EB83C : 0x1E7CD9), jne, jeLong, 2, "the dongle's answer not required (v1.06)");
        wl_patch_code(exe + (v10635 ? 0x1F2DA3 : 0x1F0DA3), jneShort, jmpShort, 1, "the dongle's deeper check passed (v1.06)");
        if (v10635)
        {
            key_serial_patch(exe + 0x1F1D80, "the dongle's ID (MK_AGP3_FINAL.exe+0x1f1d80, v1.06.35)");
            // E19-10 "USB DONGLE ERROR1" in its test menu: error 0x52, its HASP login failing (+0x1f0672).
            // Its failure stays remembered (+0x118), not raised (jump over the call and +0xb0)
            static const unsigned char raise[2] = {0x8B, 0x13}, over[2] = {0xEB, 0x0C};
            wl_patch_code(exe + 0x1F0AF6, raise, over, 2, "the dongle's login error not raised (v1.06.35)");
        }
        else
        {
            // Its boot check's camera step retries for ever without a capture device (Nono's patch)
            static const unsigned char jneCamera[2] = {0x75, 0x45}, nops[2] = {0x90, 0x90};
            wl_patch_code(exe + 0x1E7F70, jneCamera, nops, 2, "the boot check's camera step skipped (v1.06 USA)");
        }
        InitializeCriticalSection(&g_nfcLock);
        wl_vdev_register(&g_com4);
        wl_vdev_label("COM4", WL_N("Lecteur de cartes"));
    }
    else if (v110) // the same key's function (found by the key's interface GUID it looks for)
    {
        wl_hook_code(exe + 0x43AEF0, (void *)cabinet_key, &was, "the cabinet's security key (MK_AGP3_FINAL.exe+0x43aef0, v1.10)");
        // The same two as v1.18's: the first use of "last_auth.bin" (v1.18's +0x62e60, the same
        // start), the _time64 compared with the date it went offline (the same bytes)
        wl_hook_code(exe + 0x5B060, (void *)cabinet_auth_recent, &was, "the network authentication's age (MK_AGP3_FINAL.exe+0x5b060, v1.10)");
        wl_hook_code(exe + 0x5F630, (void *)cabinet_offline_limit, &was, "the offline time limit (MK_AGP3_FINAL.exe+0x5f630, v1.10)");
        InitializeCriticalSection(&g_nfcLock);
        wl_vdev_register(&g_com4);
        wl_vdev_label("COM4", WL_N("Lecteur de cartes"));
    }
    return 1;
}
