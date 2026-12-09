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

// Taito Type X, X+ and X2: Battle Gear 4 (Tuned and the first edition), Chase H.Q. 2, D1GP
// (game.exe) and Valve Limit R (launcher.exe), x86, Direct3D 9. The game finds its settings and
// saves on D:\ (and Battle Gear 4 its data in E:\data): its own folder. Its JVS I/O board is on
// COM2; Battle Gear 4's and Valve Limit R's wheel drive board on COM1; D1GP's wheel is a DirectInput
// one.

#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include <mmsystem.h>
#include <mmreg.h>
#include <dsound.h>
#include <winhttp.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>

#include "display.h"
#include "ffb.h"
#include "game.h"
#include "hooks.h"
#include "inputs.h"
#include "jvs.h"
#include "lang.h"
#include "link.h"
#include "log.h"
#include "nfcreader.h"
#include "rtprofiles.h"
#include "outputs.h"
#include "settings.h"
#include "vdev.h"
#include "vdinput.h"

enum
{
    IN_STEERING,
    IN_GAS,
    IN_BRAKE,
    IN_CLUTCH, // Battle Gear 4 Pro's (after the brake: the menu's controls page in this order)
    IN_START,
    IN_SERVICE,
    IN_TEST,
    IN_COIN,
    IN_VIEW, // Battle Gear 4's (its I/O test): player 1's bits 13, 12, 11, 9, 8, 7
    IN_HAZARD,
    IN_OVERTAKE,
    IN_SIDE_BRAKE,
    IN_SHIFT_UP, // also Chase H.Q. 2's lever: down → LOW, up → HIGH
    IN_SHIFT_DOWN,
    IN_NITRO, // Chase H.Q. 2's (its I/O test): PATO-NITRO bit 2, SHIFT-NITRO bit 12
    IN_SHIFT_NITRO,
    IN_GEAR1,  // Battle Gear 4 Pro's H shifter, 1 to 6
    IN_LEVER = IN_GEAR1 + 6, // Wacky Races' slot lever
    IN_ENTRY_KEY,            // Battle Gear 4 Tuned's NESYS entry key put in its reader
    IN_CARD,                 // Wacky Races' Aime card (its password kept, rtprofiles.cpp)
    IN_COUNT
};

static WlInput g_inputs[IN_COUNT] = {
    {"Steering", "P1_Steer", WL_INPUT_AXIS, 0, 255, 128},
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 0, 255, 0},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 0, 255, 0},
    {"Clutch", "P1_Clutch", WL_INPUT_ANALOG, 0, 255, 0},
    {"Start", "P1_Start", WL_INPUT_SWITCH, 0, 1, 0},
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0},
    {"View", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"Hazard", "Hazard", WL_INPUT_SWITCH, 0, 1, 0},
    {"Overtake", "Overtake", WL_INPUT_SWITCH, 0, 1, 0},
    {"SideBrake", "Handbrake", WL_INPUT_SWITCH, 0, 1, 0},
    {"ShiftUp", "GearUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"ShiftDown", "GearDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Nitro", "Nitro", WL_INPUT_SWITCH, 0, 1, 0},
    {"ShiftNitro", "ShiftNitro", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear1", "Gear1", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear2", "Gear2", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear3", "Gear3", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear4", "Gear4", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear5", "Gear5", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear6", "Gear6", WL_INPUT_SWITCH, 0, 1, 0},
    {"Lever", "Action", WL_INPUT_SWITCH, 0, 1, 0},
    {"EntryKey", "EntryKey", WL_INPUT_SWITCH, 0, 1, 0},
    {"Card", "P1_Card", WL_INPUT_SWITCH, 0, 1, 0},
};

static int g_entryKey; // the NESYS entry key in its reader ([Game.bg4] ENTRY_KEY at the start, EntryKey after)

enum
{
    BG4_TUNED = 1,
    BG4_ORIGINAL // the first edition, 2006
};
static int g_bg4; // the edition, 0 for Chase H.Q. 2 and D1GP
static int g_d1gp;
static int g_vlimitr;
static int g_wacky;
static void wacky_card_keys(int *lever, int *start);
static void bg4_tick(void);
static int g_pro;            // Battle Gear 4 Pro's cabinet ([Game] CABINET = PRO)
static unsigned char g_lever; // its second board's inputs: the H shifter's columns

// Both games read 3 switch bytes for one player and 10 analog channels (Chase H.Q. 2; Battle Gear
// 4 asks 8); the accelerator is channel 3 and the brake 4 in both
static void jvs_state(WlJvsState *s)
{
    static int coinWas, low;
    static unsigned short coins;
    int coin = wl_input_get(&g_inputs[IN_COIN]);
    if (coin && !coinWas)
        coins++;
    coinWas = coin;

    s->system = wl_input_get(&g_inputs[IN_TEST]) ? 0x80 : 0;
    if (wl_input_get(&g_inputs[IN_SERVICE]))
        s->player[0] |= 0x4000;
    s->coins[0] = coins;
    s->analog[3] = (unsigned short)(wl_input_get(&g_inputs[IN_GAS]) << 8);
    s->analog[4] = (unsigned short)(wl_input_get(&g_inputs[IN_BRAKE]) << 8);
    if (g_bg4)
    {
        // Battle Gear 4: Start bit 15; the steering is on COM1
        bg4_tick();
        static const unsigned short bits[] = {1u << 13, 1u << 12, 1u << 11, 1u << 9, 1u << 8, 1u << 7};
        if (wl_input_get(&g_inputs[IN_START]))
            s->player[0] |= 0x8000;
        // The NESYS entry key's sensor, bit 10, active low: set, no key in the reader (as
        // TeknoParrotUI starts it, its "Key", GPL v3; left at 0 before, a key the reader could
        // not read: "エントリーキーは使用できません"). EntryKey puts it in, then takes it out
        if (g_bg4 == BG4_TUNED)
        {
            static int held;
            int now = wl_input_get(&g_inputs[IN_ENTRY_KEY]);
            if (now && !held)
            {
                g_entryKey = !g_entryKey;
                wl_log("game: NESYS entry key %s (EntryKey)", g_entryKey ? "put in the reader" : "taken out");
            }
            held = now;
            if (!g_entryKey)
                s->player[0] |= 1u << 10;
        }
        for (int i = 0; i < (g_pro ? 4 : 6); i++)
            if (wl_input_get(&g_inputs[IN_VIEW + i]))
                s->player[0] |= bits[i];
        if (!g_pro)
            return;
        // The Pro's H shifter, as the game reads it (+0x48adf2): its rows on bits 8 ("up": 2, 4,
        // 6) and 7 ("down": 1, 3, 5), active low on this cabinet, none of them the neutral; its
        // columns on the second board, left (1, 2) 0x80 and right (5, 6) 0x40. ShiftUp and
        // ShiftDown give the rows alone: the sequential modes (AT, MT) and the test menu.
        int gear = 0;
        for (int i = 0; i < 6; i++)
            if (wl_input_get(&g_inputs[IN_GEAR1 + i]))
                gear = i + 1;
        int up = (gear && !(gear & 1)) || wl_input_get(&g_inputs[IN_SHIFT_UP]);
        int down = (gear & 1) || wl_input_get(&g_inputs[IN_SHIFT_DOWN]);
        if (!up)
            s->player[0] |= 1u << 8;
        if (!down)
            s->player[0] |= 1u << 7;
        unsigned char lever = 0;
        if (gear == 1 || gear == 2)
            lever |= 0x80;
        if (gear == 5 || gear == 6)
            lever |= 0x40;
        g_lever = lever;
        // The clutch on channel 6 (the game's analog words from +0xde: the accelerator +0xe4, the
        // brake +0xe6, the clutch +0xea read at +0x41e860, only in a race; the test menu's
        // ADJUSTMENT calibrates it)
        s->analog[6] = (unsigned short)(wl_input_get(&g_inputs[IN_CLUTCH]) << 8);
        return;
    }
    if (g_d1gp)
    {
        // D1GP (its I/O test): START bit 3, VIEW CHANGE 2, SHIFT DOWN 8, SHIFT UP 9, SIDE BRAKE
        // 10, SERVICE 14 (above); the wheel and the pedals on its DirectInput wheel (below)
        if (wl_input_get(&g_inputs[IN_START]))
            s->player[0] |= 1u << 3;
        if (wl_input_get(&g_inputs[IN_VIEW]))
            s->player[0] |= 1u << 2;
        if (wl_input_get(&g_inputs[IN_SHIFT_DOWN]))
            s->player[0] |= 1u << 8;
        if (wl_input_get(&g_inputs[IN_SHIFT_UP]))
            s->player[0] |= 1u << 9;
        if (wl_input_get(&g_inputs[IN_SIDE_BRAKE]))
            s->player[0] |= 1u << 10;
        return;
    }
    if (g_vlimitr)
    {
        // Valve Limit R (its I/O check): START bit 15, SERVICE 14 (above), NITRO 13, VIEW 12, SIDE
        // BRAKE 11, SHIFT UP 10, SHIFT DOWN 9; the accelerator on channel 1, the brake on 2 (its
        // "BG3 I/O" library takes 1 to 3, +0x41ac50); the steering on COM1
        static const unsigned short bits[] = {1u << 15, 1u << 13, 1u << 12, 1u << 11, 1u << 10, 1u << 9};
        const int inputs[] = {IN_START, IN_NITRO, IN_VIEW, IN_SIDE_BRAKE, IN_SHIFT_UP, IN_SHIFT_DOWN};
        for (int i = 0; i < 6; i++)
            if (wl_input_get(&g_inputs[inputs[i]]))
                s->player[0] |= bits[i];
        s->analog[1] = (unsigned short)(wl_input_get(&g_inputs[IN_GAS]) << 8);
        s->analog[2] = (unsigned short)(wl_input_get(&g_inputs[IN_BRAKE]) << 8);
        s->analog[3] = s->analog[4] = 0;
        return;
    }
    if (g_wacky)
    {
        // Wacky Races (its I/O check): START bit 2, VIEW 3 (the test menu's SELECT), the slot
        // LEVER 12, SERVICE 14 (above); as Chase H.Q. 2, the wheel on channel 2, the accelerator
        // and the brake on 3 and 4 (above)
        int lever = 0, start = 0;
        wacky_card_keys(&lever, &start); // the Aime card opening the password's entry
        if (wl_input_get(&g_inputs[IN_START]) || start)
            s->player[0] |= 1u << 2;
        if (wl_input_get(&g_inputs[IN_VIEW]))
            s->player[0] |= 1u << 3;
        if (wl_input_get(&g_inputs[IN_LEVER]) || lever)
            s->player[0] |= 1u << 12;
        s->analog[2] = (unsigned short)(wl_input_get(&g_inputs[IN_STEERING]) << 8);
        return;
    }
    // Chase H.Q. 2: Start bit 3, the steering on channel 2, the two-position lever held where it
    // was put (bit 13 set in LOW)
    if (wl_input_get(&g_inputs[IN_SHIFT_DOWN]))
        low = 1;
    if (wl_input_get(&g_inputs[IN_SHIFT_UP]))
        low = 0;
    if (wl_input_get(&g_inputs[IN_START]))
        s->player[0] |= 1u << 3;
    if (low)
        s->player[0] |= 1u << 13;
    if (wl_input_get(&g_inputs[IN_NITRO]))
        s->player[0] |= 1u << 2;
    if (wl_input_get(&g_inputs[IN_SHIFT_NITRO]))
        s->player[0] |= 1u << 12;
    s->analog[2] = (unsigned short)(wl_input_get(&g_inputs[IN_STEERING]) << 8);
}

// Chase H.Q. 2's analog outputs (its I/O test): 0 the START button's lamp, 3 the PATO button's
// lamp (red), dimmed through 0..255 (the high byte); 4 lit during its attract; sent as values to the
// network outputs. Its general outputs (RawLamps, RawLamps1) hold the six PATO LIGHT (1 to 6:
// lamp11, lamp5, lamp6, lamp8, lamp12, lamp7), the motor (lamp2 to lamp4, lamp9, lamp10) and lamp1,
// always lit
static int g_chq2Analog = -1;

static void chq2_declare_outputs(void)
{
    static const char *const names[6] = {"start_lamp", "analog1", "analog2", "pato_lamp_r", "analog4", "analog5"};
    static const char *const about[6] = {WL_N("Lampe du bouton START, 0 éteinte à 255"), WL_N("Sortie analogique JVS 1"),
                                         WL_N("Sortie analogique JVS 2"), WL_N("Lampe du bouton PATO (rouge), 0 éteinte à 255"),
                                         WL_N("Sortie analogique JVS 4 (allumée pendant l'attente)"), WL_N("Sortie analogique JVS 5")};
    for (int i = 0; i < 6; i++)
    {
        int n = wl_outputs_declare_value(names[i], wl_tr("intensité (0-255)"), wl_tr(about[i]));
        if (!i)
            g_chq2Analog = n;
    }
    static const char *lamps[16];
    static const char *const pato[6] = {WL_N("PATO LIGHT 1"), WL_N("PATO LIGHT 2"), WL_N("PATO LIGHT 3"),
                                        WL_N("PATO LIGHT 4"), WL_N("PATO LIGHT 5"), WL_N("PATO LIGHT 6")};
    static const int patoLamp[6] = {11, 5, 6, 8, 12, 7};
    for (int i = 0; i < 6; i++)
        lamps[patoLamp[i]] = wl_tr(pato[i]);
    lamps[1] = wl_tr("Toujours allumée");
    lamps[2] = lamps[3] = lamps[4] = lamps[9] = lamps[10] = wl_tr("Moteur du volant");
    wl_outputs_name_lamps(NULL, lamps, 16);
}

// The outputs logged on change, to work out Chase H.Q. 2's steering motor (I/O test: "STEERING
// MOTOR", both nitro buttons held)
static void jvs_analog_output(const unsigned short *values, int channels)
{
    for (int ch = 0; g_chq2Analog >= 0 && ch < channels && ch < 6; ch++)
        wl_outputs_value(g_chq2Analog + ch, values[ch] >> 8);
    static unsigned short last[16];
    static int logged;
    if (memcmp(last, values, channels * sizeof values[0]) && logged++ < 400)
    {
        char line[160];
        int n = 0;
        for (int ch = 0; ch < channels; ch++)
            n += snprintf(line + n, sizeof line - n, " %04x", values[ch]);
        wl_log("jvs: analog outputs%s", line);
    }
    memcpy(last, values, channels * sizeof values[0]);
}

// [Game.chasehq2] FFB_STRENGTH: the motor's torque scaled (100: 15 is the wheel's full force).
// FFB_AVERAGE: the torque averaged over that many milliseconds. Beside a soft centring torque (1 to
// 5 as the wheel turns), the game gives full torques one frame in two (15, 0, 15, 0 at its 30 frames
// a second: bumps, crashes): their mean can be given instead (0 by default: a simulated cabinet's
// wheel swung more, the mean coming later).
// FFB_DAMPER: a damper the wheel plays against its own speed
static volatile LONG g_chq2Strength = 100, g_chq2Average = 0;

static void chq2_strength_apply(const char *value)
{
    int percent = value && *value ? atoi(value) : 100;
    percent = percent < 0 ? 0 : percent > 200 ? 200 : percent;
    if (percent != (int)g_chq2Strength)
        wl_log("chase h.q. 2: the game's force at %d%%", percent);
    InterlockedExchange(&g_chq2Strength, percent);
}

static void chq2_average_apply(const char *value)
{
    int ms = value ? atoi(value) : 0;
    ms = ms < 0 ? 0 : ms > 200 ? 200 : ms;
    if (ms != (int)g_chq2Average)
        wl_log("chase h.q. 2: the motor's torque averaged over %d ms", ms);
    InterlockedExchange(&g_chq2Average, ms);
}

static void chq2_damper_apply(const char *value)
{
    int percent = value ? atoi(value) : 0;
    percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    static int last = -1;
    if (percent != last)
        wl_log("chase h.q. 2: the wheel's damper %d%%", percent);
    last = percent;
    wl_ffb_set_conditions(0, 0, 0, percent / 100.0);
}

// The torque held since each change, its mean over the last FFB_AVERAGE ms
static double chq2_mean_torque(int torque)
{
    static struct
    {
        ULONGLONG at;
        int torque;
    } held[64];
    static int count;
    ULONGLONG now = GetTickCount64();
    int window = (int)g_chq2Average;
    if (window <= 0)
    {
        count = 0;
        return torque;
    }
    if (!count || held[count - 1].torque != torque)
    {
        if (count == (int)(sizeof held / sizeof held[0]))
            memmove(held, held + 1, --count * sizeof held[0]);
        held[count].at = now;
        held[count].torque = torque;
        count++;
    }
    ULONGLONG from = now - window;
    double sum = 0;
    for (int i = count - 1; i >= 0; i--)
    {
        ULONGLONG start = held[i].at > from ? held[i].at : from, end = i == count - 1 ? now : held[i + 1].at;
        if (end > start)
            sum += (double)(end - start) * held[i].torque;
        if (held[i].at <= from)
        {
            memmove(held, held + i, (count - i) * sizeof held[0]); // older ones no longer needed
            count -= i;
            break;
        }
    }
    ULONGLONG span = now - (held[0].at > from ? held[0].at : from);
    return span ? sum / (double)span : torque;
}

// Chase H.Q. 2's steering motor is in its general outputs: a torque of 0..15 in four bits (byte 0
// 0x10, byte 1 0x40, byte 0 0x08, byte 1 0x20, lowest first) and its direction (byte 0 0x20), seen
// in its I/O test's motor test (both nitro buttons held: 0 to 15 and back, then the other way)
static void jvs_output(const unsigned char *data, int length)
{
    static unsigned char last[8];
    static int logged;
    // Chase H.Q. 2's motor (D1GP's is its DirectInput wheel's)
    if (!g_bg4 && !g_d1gp && !g_vlimitr && length >= 2)
    {
        int torque = (data[0] >> 4 & 1) | (data[1] >> 6 & 1) << 1 | (data[0] >> 3 & 1) << 2 | (data[1] >> 5 & 1) << 3;
        if (data[0] & 0x20)
            torque = -torque;
        static int lastTorque, torqueLogged;
        if (torque != lastTorque && torqueLogged++ < 300)
            wl_log("steering motor: %d (steering %d)", torque, wl_input_get(&g_inputs[IN_STEERING]));
        lastTorque = torque;
        wl_ffb_set(chq2_mean_torque(torque) / 15.0 * g_chq2Strength / 100.0);
    }
    if (length > 8)
        length = 8;
    if (memcmp(last, data, length) && logged++ < 60)
    {
        char line[64];
        int n = 0;
        for (int i = 0; i < length; i++)
            n += snprintf(line + n, sizeof line - n, " %02x", data[i]);
        wl_log("jvs: outputs%s", line);
    }
    memcpy(last, data, length);
}

static WlJvsBoard g_jvs = {"COM2", "SEGA ENTERPRISES,LTD.;I/O BD JVS;837-14572;Ver1.00;2005/10", 2, 2, 2, 10, 10, 20, jvs_state, jvs_output, 1, jvs_analog_output};

// Battle Gear 4 Pro's second board: the shifter's columns (set by the first board's poll) and its
// gate, moved by a motor between the sequential modes (AT, MT) and the H of "6-speed MT". The game
// drives it by the outputs 0x80 and 0x40 in turn, 4 s each (+0x41f098), until its two sensors give
// the position it wants, "SHIFT SEN1" (0x20) alone or "SEN2" (0x10) alone, both active low
// (+0x41df70, +0x41e0a0), then stops it: here the gate is where the last of them sent it, 0x80
// SEN1's side.
static int g_gate = 1; // 1 SEN1's side, 2 SEN2's

static void pro_state(WlJvsState *s)
{
    s->misc[0] = (unsigned char)(g_lever | (g_gate == 1 ? 0x10 : 0x20));
}

static void pro_output(const unsigned char *data, int length)
{
    if (length < 1)
        return;
    int gate = data[0] & 0x80 ? 1 : data[0] & 0x40 ? 2 : g_gate;
    if (gate != g_gate)
        wl_log("shifter gate: to %s's side", gate == 1 ? "SEN1" : "SEN2");
    g_gate = gate;
}

static WlJvsBoard g_jvsPro = {"COM2", "SEGA ENTERPRISES,LTD.;I/O BD JVS;837-14572;Ver1.00;2005/10", 1, 2, 0, 0, 0, 16, pro_state, pro_output, 1, NULL};

// The cabinet's drives D: and E: are there, fixed disks, and E:\ is the current folder (as
// OpenParrot's TypeX2Generic.cpp gives them, GPL v3: the game quits at once without them)
static DWORD(WINAPI *oGetLogicalDrives)(void);
static DWORD WINAPI hGetLogicalDrives(void)
{
    return oGetLogicalDrives() | 1u << 3 | 1u << 4;
}

static UINT(WINAPI *oGetDriveTypeA)(LPCSTR);
static UINT WINAPI hGetDriveTypeA(LPCSTR root)
{
    if (root && (root[0] == 'D' || root[0] == 'd' || root[0] == 'E' || root[0] == 'e') && root[1] == ':')
        return DRIVE_FIXED;
    return oGetDriveTypeA(root);
}

static DWORD(WINAPI *oGetCurrentDirectoryA)(DWORD, LPSTR);
static DWORD WINAPI hGetCurrentDirectoryA(DWORD size, LPSTR buffer)
{
    if (wl_busy())
        return oGetCurrentDirectoryA(size, buffer);
    if (!buffer || size < 4)
        return 4;
    memcpy(buffer, "E:\\", 4);
    return 3;
}

static WlHook g_hooks[] = {
    WL_HOOK(L"kernel32.dll", GetLogicalDrives),
    WL_HOOK(L"kernel32.dll", GetDriveTypeA),
    WL_HOOK(L"kernel32.dll", GetCurrentDirectoryA),
};

// The game's window always the one in front: Battle Gear 4's sound starts only then (+0x255bf0
// compares GetForegroundWindow with its window, and the boot waits for the sound forever, black).
// Only the game's own calls (its import table): windowsloader's keyboard and menu still see the
// real one.
static HWND(WINAPI *oGetForegroundWindow)(void);
static HWND WINAPI hGetForegroundWindow(void)
{
    HWND w = wl_display_hwnd();
    return w ? w : oGetForegroundWindow();
}

// ------------------------------------------------------------------------------
// Sound (Battle Gear 4): the game asks DirectSound for 7.1 speakers (SetSpeakerConfig, a setting of
// the PC on older Windows: ignored), then builds its primary format with as many channels as
// GetSpeakerConfig gives, in a plain WAVEFORMATEX that DirectSound refuses past 2 channels
// (SetFormat: DSERR_ALLOCATED, on a PC set to 5.1 or 7.1); the boot then waits for the sound
// forever, black. The first edition is told stereo: its mixer makes two mono buffers, side left
// and right. Tuned told stereo plays its effects but not its music (the same with other loaders,
// music back with 5.1 speakers): [Game.bg4] SPEAKERS = CABINET (the
// default) gives it the speakers it asks for (7.1), and each format of more than 2 channels it
// gives in a plain WAVEFORMATEX is given to DirectSound as a WAVEFORMATEXTENSIBLE, which it takes
// whatever the PC's speakers and mixes down to them (this laptop, stereo: 6 and 8 channels plain
// refused, DSERR_ALLOCATED for the primary buffer, E_INVALIDARG for the others; extensible taken
// and played). STEREO: as before.
// ------------------------------------------------------------------------------

static int g_bg4Cabinet71;    // Tuned, SPEAKERS = CABINET
static DWORD g_askedSpeakers; // the game's SetSpeakerConfig

static HRESULT(STDMETHODCALLTYPE *oGetSpeakerConfig)(void *, DWORD *);
static HRESULT STDMETHODCALLTYPE hGetSpeakerConfig(void *ds, DWORD *config)
{
    HRESULT hr = oGetSpeakerConfig(ds, config);
    if (SUCCEEDED(hr) && config)
    {
        DWORD given = g_bg4Cabinet71 ? (g_askedSpeakers ? g_askedSpeakers : DSSPEAKER_7POINT1_SURROUND) : DSSPEAKER_STEREO;
        static int logged;
        if (!logged++ && *config != given)
            wl_log("sound: speakers 0x%lx given to the game as 0x%lx (%s)", *config, given,
                   g_bg4Cabinet71 ? "the cabinet's, as it asks; Windows mixes them down to the PC's" : "stereo");
        *config = given;
    }
    return hr;
}

static HRESULT(STDMETHODCALLTYPE *oSetSpeakerConfig)(void *, DWORD);
static HRESULT STDMETHODCALLTYPE hSetSpeakerConfig(void *ds, DWORD config)
{
    g_askedSpeakers = config;
    return DS_OK;
}

// A plain format of more than 2 channels as an extensible one (the usual speakers of each count)
static const WAVEFORMATEX *extensible(const WAVEFORMATEX *f, WAVEFORMATEXTENSIBLE *x)
{
    static const DWORD masks[9] = {0, 0x4, 0x3, 0x7, 0x33, 0x37, 0x3F, 0x13F, 0x63F};
    if (!f || f->nChannels <= 2 || f->nChannels > 8 || (f->wFormatTag != WAVE_FORMAT_PCM && f->wFormatTag != WAVE_FORMAT_IEEE_FLOAT))
        return f;
    static const GUID pcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
    static const GUID flt = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
    memset(x, 0, sizeof *x);
    x->Format = *f;
    x->Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    x->Format.cbSize = sizeof *x - sizeof x->Format;
    x->Samples.wValidBitsPerSample = f->wBitsPerSample;
    x->dwChannelMask = masks[f->nChannels];
    x->SubFormat = f->wFormatTag == WAVE_FORMAT_PCM ? pcm : flt;
    return &x->Format;
}

static void log_format(const char *what, const WAVEFORMATEX *f, const WAVEFORMATEX *given, DWORD flags, HRESULT hr)
{
    static volatile LONG count;
    if (InterlockedIncrement(&count) > 40)
        return;
    if (!f)
        wl_log("sound: %s flags 0x%lx -> 0x%08lx", what, flags, (unsigned long)hr);
    else
        wl_log("sound: %s flags 0x%lx, %u channels (speakers 0x%lx), %lu Hz, %u bits, format %u%s -> 0x%08lx", what, flags, f->nChannels,
               f->wFormatTag == WAVE_FORMAT_EXTENSIBLE && f->cbSize >= 22 ? ((const WAVEFORMATEXTENSIBLE *)f)->dwChannelMask : 0,
               f->nSamplesPerSec, f->wBitsPerSample, f->wFormatTag, given != f ? " (given extensible)" : "", (unsigned long)hr);
}

static HRESULT(STDMETHODCALLTYPE *oBg4SetFormat)(IDirectSoundBuffer *, LPCWAVEFORMATEX);
static HRESULT STDMETHODCALLTYPE hBg4SetFormat(IDirectSoundBuffer *b, LPCWAVEFORMATEX f)
{
    WAVEFORMATEXTENSIBLE x;
    const WAVEFORMATEX *given = extensible(f, &x);
    HRESULT hr = oBg4SetFormat(b, given);
    log_format("primary format", f, given, 0, hr);
    return hr;
}

static HRESULT(STDMETHODCALLTYPE *oBg4CreateSoundBuffer)(IDirectSound8 *, LPCDSBUFFERDESC, LPDIRECTSOUNDBUFFER *, LPUNKNOWN);
static HRESULT STDMETHODCALLTYPE hBg4CreateSoundBuffer(IDirectSound8 *ds, LPCDSBUFFERDESC desc, LPDIRECTSOUNDBUFFER *out, LPUNKNOWN outer)
{
    WAVEFORMATEXTENSIBLE x;
    DSBUFFERDESC d;
    const WAVEFORMATEX *given = NULL;
    if (desc && desc->dwSize >= sizeof(DSBUFFERDESC1))
    {
        memset(&d, 0, sizeof d);
        memcpy(&d, desc, desc->dwSize < sizeof d ? desc->dwSize : sizeof d);
        given = extensible(desc->lpwfxFormat, &x);
        d.lpwfxFormat = (LPWAVEFORMATEX)given;
    }
    HRESULT hr = oBg4CreateSoundBuffer(ds, given ? &d : desc, out, outer);
    log_format(desc && (desc->dwFlags & DSBCAPS_PRIMARYBUFFER) ? "primary buffer" : "buffer", desc ? desc->lpwfxFormat : NULL, given,
               desc ? desc->dwFlags : 0, hr);
    static int hooked;
    if (SUCCEEDED(hr) && out && *out && desc && (desc->dwFlags & DSBCAPS_PRIMARYBUFFER) && !hooked++) // IDirectSoundBuffer: SetFormat 14
        wl_hook_code((*(void ***)*out)[14], (void *)hBg4SetFormat, (void **)&oBg4SetFormat, "IDirectSoundBuffer::SetFormat");
    return hr;
}

static HRESULT(WINAPI *oDirectSoundCreate8)(LPCGUID, LPDIRECTSOUND8 *, LPUNKNOWN);
static HRESULT WINAPI hDirectSoundCreate8(LPCGUID device, LPDIRECTSOUND8 *out, LPUNKNOWN outer)
{
    HRESULT hr = oDirectSoundCreate8(device, out, outer);
    static int hooked;
    if (SUCCEEDED(hr) && out && *out && !hooked++)
    {
        void **vt = *(void ***)*out; // IDirectSound8: CreateSoundBuffer 3, GetSpeakerConfig 8, SetSpeakerConfig 9
        wl_hook_code(vt[3], (void *)hBg4CreateSoundBuffer, (void **)&oBg4CreateSoundBuffer, "IDirectSound8::CreateSoundBuffer");
        wl_hook_code(vt[8], (void *)hGetSpeakerConfig, (void **)&oGetSpeakerConfig, "IDirectSound8::GetSpeakerConfig");
        wl_hook_code(vt[9], (void *)hSetSpeakerConfig, (void **)&oSetSpeakerConfig, "IDirectSound8::SetSpeakerConfig");
    }
    return hr;
}

static WlHook g_bg4Hooks[] = {
    WL_HOOK(L"dsound.dll", DirectSoundCreate8),
};

// ------------------------------------------------------------------------------
// Chase H.Q. 2's 3D sound: each frame it moves the DirectSound 3D listener (deferred), then
// commits the deferred settings; its sounds' places it gives at once, in the world's coordinates
// (a race: some hundreds of units from the origin, their distances 5 to 50). Where DirectSound 3D
// goes through the audio service for each buffer (this laptop's Windows 11: about 0.3 s to create a
// 3D buffer, a second for a commit with the game's forty; 170 to 250 ms on a cabinet), the game
// draws a frame a second: once a commit has taken more than 100 ms, the next ones are skipped. The
// listener then stayed at the origin and every sound past its largest distance, far quieter (the
// effects barely heard, the voices lost). So the sounds are made head-relative: each place the
// game gives (position, velocity) is turned into the listener's frame with the listener the game
// last set (its position, velocity, orientation), whatever DirectSound has committed.
// ------------------------------------------------------------------------------

static int g_slowCommits;

static SRWLOCK g_listenerLock = SRWLOCK_INIT;
static D3DVECTOR g_lPos, g_lVel, g_lFront = {0, 0, 1}, g_lTop = {0, 1, 0};

static HRESULT(STDMETHODCALLTYPE *oCommitDeferredSettings)(IDirectSound3DListener *);
static HRESULT STDMETHODCALLTYPE hCommitDeferredSettings(IDirectSound3DListener *listener)
{
    if (g_slowCommits)
        return DS_OK;
    ULONGLONG start = GetTickCount64();
    HRESULT hr = oCommitDeferredSettings(listener);
    ULONGLONG ms = GetTickCount64() - start;
    if (ms > 100)
    {
        g_slowCommits = 1;
        wl_log("sound: a 3D update took %llu ms (DirectSound 3D slow on this PC): the next ones skipped (the sounds placed around the "
               "listener by windowsloader)",
               ms);
    }
    return hr;
}

static HRESULT(STDMETHODCALLTYPE *oListenerSetPosition)(IDirectSound3DListener *, D3DVALUE, D3DVALUE, D3DVALUE, DWORD);
static HRESULT STDMETHODCALLTYPE hListenerSetPosition(IDirectSound3DListener *l, D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD apply)
{
    AcquireSRWLockExclusive(&g_listenerLock);
    g_lPos.x = x, g_lPos.y = y, g_lPos.z = z;
    ReleaseSRWLockExclusive(&g_listenerLock);
    return oListenerSetPosition(l, x, y, z, apply);
}

static HRESULT(STDMETHODCALLTYPE *oListenerSetVelocity)(IDirectSound3DListener *, D3DVALUE, D3DVALUE, D3DVALUE, DWORD);
static HRESULT STDMETHODCALLTYPE hListenerSetVelocity(IDirectSound3DListener *l, D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD apply)
{
    AcquireSRWLockExclusive(&g_listenerLock);
    g_lVel.x = x, g_lVel.y = y, g_lVel.z = z;
    ReleaseSRWLockExclusive(&g_listenerLock);
    return oListenerSetVelocity(l, x, y, z, apply);
}

static HRESULT(STDMETHODCALLTYPE *oListenerSetOrientation)(IDirectSound3DListener *, D3DVALUE, D3DVALUE, D3DVALUE, D3DVALUE, D3DVALUE, D3DVALUE,
                                                           DWORD);
static HRESULT STDMETHODCALLTYPE hListenerSetOrientation(IDirectSound3DListener *l, D3DVALUE fx, D3DVALUE fy, D3DVALUE fz, D3DVALUE tx, D3DVALUE ty,
                                                         D3DVALUE tz, DWORD apply)
{
    AcquireSRWLockExclusive(&g_listenerLock);
    g_lFront.x = fx, g_lFront.y = fy, g_lFront.z = fz;
    g_lTop.x = tx, g_lTop.y = ty, g_lTop.z = tz;
    ReleaseSRWLockExclusive(&g_listenerLock);
    return oListenerSetOrientation(l, fx, fy, fz, tx, ty, tz, apply);
}

static HRESULT(STDMETHODCALLTYPE *oListenerSetAll)(IDirectSound3DListener *, LPCDS3DLISTENER, DWORD);
static HRESULT STDMETHODCALLTYPE hListenerSetAll(IDirectSound3DListener *l, LPCDS3DLISTENER p, DWORD apply)
{
    if (p)
    {
        AcquireSRWLockExclusive(&g_listenerLock);
        g_lPos = p->vPosition, g_lVel = p->vVelocity, g_lFront = p->vOrientFront, g_lTop = p->vOrientTop;
        ReleaseSRWLockExclusive(&g_listenerLock);
    }
    return oListenerSetAll(l, p, apply);
}

// A point (or a velocity) of the world in the listener's frame (DirectSound's: x right, y up, z ahead)
static D3DVECTOR to_listener(D3DVECTOR v, int velocity)
{
    AcquireSRWLockShared(&g_listenerLock);
    D3DVECTOR o = velocity ? g_lVel : g_lPos, f = g_lFront, t = g_lTop;
    ReleaseSRWLockShared(&g_listenerLock);
    double fl = sqrt(f.x * f.x + f.y * f.y + f.z * f.z);
    if (fl < 1e-6)
        f.x = 0, f.y = 0, f.z = 1, fl = 1;
    double fx = f.x / fl, fy = f.y / fl, fz = f.z / fl;
    double dot = t.x * fx + t.y * fy + t.z * fz; // the top made square to the front
    double tx = t.x - dot * fx, ty = t.y - dot * fy, tz = t.z - dot * fz, tl = sqrt(tx * tx + ty * ty + tz * tz);
    if (tl < 1e-6)
        tx = 0, ty = 1, tz = 0, tl = 1;
    tx /= tl, ty /= tl, tz /= tl;
    double rx = ty * fz - tz * fy, ry = tz * fx - tx * fz, rz = tx * fy - ty * fx; // right = top x front
    double dx = v.x - o.x, dy = v.y - o.y, dz = v.z - o.z;
    D3DVECTOR r;
    r.x = (D3DVALUE)(dx * rx + dy * ry + dz * rz);
    r.y = (D3DVALUE)(dx * tx + dy * ty + dz * tz);
    r.z = (D3DVALUE)(dx * fx + dy * fy + dz * fz);
    return r;
}

static HRESULT(STDMETHODCALLTYPE *oBufferSetPosition)(IDirectSound3DBuffer *, D3DVALUE, D3DVALUE, D3DVALUE, DWORD);
static HRESULT STDMETHODCALLTYPE hBufferSetPosition(IDirectSound3DBuffer *b, D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD apply)
{
    D3DVECTOR v = {x, y, z};
    v = to_listener(v, 0);
    static volatile LONG told;
    if ((fabs(x) + fabs(z) > 50) && InterlockedIncrement(&told) <= 10)
        wl_log("sound: a sound at %.1f %.1f %.1f, at %.1f %.1f %.1f from the listener", x, y, z, v.x, v.y, v.z);
    return oBufferSetPosition(b, v.x, v.y, v.z, apply);
}

static HRESULT(STDMETHODCALLTYPE *oBufferSetVelocity)(IDirectSound3DBuffer *, D3DVALUE, D3DVALUE, D3DVALUE, DWORD);
static HRESULT STDMETHODCALLTYPE hBufferSetVelocity(IDirectSound3DBuffer *b, D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD apply)
{
    D3DVECTOR v = {x, y, z};
    v = to_listener(v, 1);
    return oBufferSetVelocity(b, v.x, v.y, v.z, apply);
}

static HRESULT(STDMETHODCALLTYPE *oBufferSetMode)(IDirectSound3DBuffer *, DWORD, DWORD);
static HRESULT STDMETHODCALLTYPE hBufferSetMode(IDirectSound3DBuffer *b, DWORD mode, DWORD apply)
{
    return oBufferSetMode(b, mode == DS3DMODE_NORMAL ? DS3DMODE_HEADRELATIVE : mode, apply);
}

static HRESULT(STDMETHODCALLTYPE *oBufferSetAll)(IDirectSound3DBuffer *, LPCDS3DBUFFER, DWORD);
static HRESULT STDMETHODCALLTYPE hBufferSetAll(IDirectSound3DBuffer *b, LPCDS3DBUFFER p, DWORD apply)
{
    if (!p)
        return oBufferSetAll(b, p, apply);
    DS3DBUFFER q = *p;
    q.vPosition = to_listener(p->vPosition, 0);
    q.vVelocity = to_listener(p->vVelocity, 1);
    if (q.dwMode == DS3DMODE_NORMAL)
        q.dwMode = DS3DMODE_HEADRELATIVE;
    return oBufferSetAll(b, &q, apply);
}

// A new 3D buffer made head-relative (its place at the listener's until the game gives one)
static void head_relative(IDirectSoundBuffer *buffer)
{
    IDirectSound3DBuffer *b3 = NULL;
    if (!buffer || FAILED(buffer->QueryInterface(IID_IDirectSound3DBuffer, (void **)&b3)) || !b3)
        return;
    static int hooked;
    if (!hooked++)
    {
        void **vt = *(void ***)b3; // IDirectSound3DBuffer: SetAllParameters 12, SetMode 18, SetPosition 19, SetVelocity 20
        wl_hook_code(vt[12], (void *)hBufferSetAll, (void **)&oBufferSetAll, "IDirectSound3DBuffer::SetAllParameters");
        wl_hook_code(vt[18], (void *)hBufferSetMode, (void **)&oBufferSetMode, "IDirectSound3DBuffer::SetMode");
        wl_hook_code(vt[19], (void *)hBufferSetPosition, (void **)&oBufferSetPosition, "IDirectSound3DBuffer::SetPosition");
        wl_hook_code(vt[20], (void *)hBufferSetVelocity, (void **)&oBufferSetVelocity, "IDirectSound3DBuffer::SetVelocity");
        wl_log("sound: the 3D sounds placed around the listener the game sets (head-relative)");
    }
    if (oBufferSetMode)
        oBufferSetMode(b3, DS3DMODE_HEADRELATIVE, DS3D_IMMEDIATE);
    b3->Release();
}

static HRESULT(STDMETHODCALLTYPE *oDuplicateSoundBuffer)(IDirectSound *, LPDIRECTSOUNDBUFFER, LPDIRECTSOUNDBUFFER *);
static HRESULT STDMETHODCALLTYPE hDuplicateSoundBuffer(IDirectSound *ds, LPDIRECTSOUNDBUFFER b, LPDIRECTSOUNDBUFFER *out)
{
    HRESULT hr = oDuplicateSoundBuffer(ds, b, out);
    if (SUCCEEDED(hr) && out)
        head_relative(*out);
    return hr;
}

// [Game.chasehq2] SOUND_GAIN (dB, 0 by default): every volume the game gives its sounds raised by
// that much (at most DirectSound's full volume). Its test menu's BGM and SE volumes are 1.7 dB a
// step, full volume at 18 and 16 (+0x427150, +0x427180; 8, the factory's, 17 and 13.6 dB down): those
// first, this for a cabinet whose menu cannot reach them. The volume read back is the game's own
static volatile LONG g_chq2Gain; // hundredths of a decibel

static void chq2_gain_apply(const char *value)
{
    int db = value ? atoi(value) : 0;
    db = db < 0 ? 0 : db > 20 ? 20 : db;
    if (db * 100 != (int)g_chq2Gain)
        wl_log("sound: the game's sounds %d dB louder (SOUND_GAIN)", db);
    InterlockedExchange(&g_chq2Gain, db * 100);
}

static HRESULT(STDMETHODCALLTYPE *oBufferSetVolume)(IDirectSoundBuffer *, LONG);
static HRESULT STDMETHODCALLTYPE hBufferSetVolume(IDirectSoundBuffer *b, LONG volume)
{
    LONG v = volume + g_chq2Gain;
    return oBufferSetVolume(b, v > DSBVOLUME_MAX ? DSBVOLUME_MAX : v < DSBVOLUME_MIN ? DSBVOLUME_MIN : v);
}

static HRESULT(STDMETHODCALLTYPE *oBufferGetVolume)(IDirectSoundBuffer *, LPLONG);
static HRESULT STDMETHODCALLTYPE hBufferGetVolume(IDirectSoundBuffer *b, LPLONG volume)
{
    HRESULT hr = oBufferGetVolume(b, volume);
    if (SUCCEEDED(hr) && volume && *volume > DSBVOLUME_MIN)
        *volume = *volume - g_chq2Gain < DSBVOLUME_MIN ? DSBVOLUME_MIN : *volume - g_chq2Gain;
    return hr;
}

static HRESULT(STDMETHODCALLTYPE *oCreateSoundBuffer)(IDirectSound *, LPCDSBUFFERDESC, LPDIRECTSOUNDBUFFER *, LPUNKNOWN);
static HRESULT STDMETHODCALLTYPE hCreateSoundBuffer(IDirectSound *ds, LPCDSBUFFERDESC desc, LPDIRECTSOUNDBUFFER *out, LPUNKNOWN outer)
{
    HRESULT hr = oCreateSoundBuffer(ds, desc, out, outer);
    if (FAILED(hr) || !out || !*out || !desc)
        return hr;
    if (!(desc->dwFlags & DSBCAPS_PRIMARYBUFFER))
    {
        static int volumeHooked;
        if (!volumeHooked++) // IDirectSoundBuffer: GetVolume 6, SetVolume 15
        {
            void **vt = *(void ***)*out;
            wl_hook_code(vt[6], (void *)hBufferGetVolume, (void **)&oBufferGetVolume, "IDirectSoundBuffer::GetVolume");
            wl_hook_code(vt[15], (void *)hBufferSetVolume, (void **)&oBufferSetVolume, "IDirectSoundBuffer::SetVolume");
        }
        if (desc->dwFlags & DSBCAPS_CTRL3D)
            head_relative(*out);
        return hr;
    }
    if (!(desc->dwFlags & DSBCAPS_CTRL3D))
        return hr;
    static int hooked;
    // The listener is the primary buffer's: its vtable hooked once (IDirectSound3DListener:
    // SetAllParameters 10, SetOrientation 13, SetPosition 14, SetVelocity 16, CommitDeferredSettings 17)
    IDirectSound3DListener *listener = NULL;
    if (!hooked && SUCCEEDED((*out)->QueryInterface(IID_IDirectSound3DListener, (void **)&listener)) && listener)
    {
        hooked = 1;
        void **vt = *(void ***)listener;
        wl_hook_code(vt[10], (void *)hListenerSetAll, (void **)&oListenerSetAll, "IDirectSound3DListener::SetAllParameters");
        wl_hook_code(vt[13], (void *)hListenerSetOrientation, (void **)&oListenerSetOrientation, "IDirectSound3DListener::SetOrientation");
        wl_hook_code(vt[14], (void *)hListenerSetPosition, (void **)&oListenerSetPosition, "IDirectSound3DListener::SetPosition");
        wl_hook_code(vt[16], (void *)hListenerSetVelocity, (void **)&oListenerSetVelocity, "IDirectSound3DListener::SetVelocity");
        wl_hook_code(vt[17], (void *)hCommitDeferredSettings, (void **)&oCommitDeferredSettings, "IDirectSound3DListener::CommitDeferredSettings");
        listener->Release();
    }
    return hr;
}

// Its volume: from its test menu's setting it sets its own volume by winmm (waveOutSetVolume or a
// mixer's control), which Windows makes the game's volume in its mixer (10 % on a cabinet, set back
// within seconds when put back to 100 %): with [Game.chasehq2] SOUND_VOLUME (percent, 0: the game's
// own) its calls are answered done and left out, and the game's volume in Windows' mixer is that one
static volatile LONG g_chq2Volume; // percent, 0: the game's

// The game's sessions in Windows' mixer (each output device's, this process's) set to SOUND_VOLUME;
// returns how many were found
static int chq2_set_sessions(IMMDeviceEnumerator *e, float target)
{
    IMMDeviceCollection *devices = NULL;
    UINT n = 0;
    int found = 0;
    if (FAILED(e->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices)) || FAILED(devices->GetCount(&n)))
        n = 0;
    for (UINT d = 0; d < n; d++)
    {
        IMMDevice *dev = NULL;
        IAudioSessionManager2 *m = NULL;
        IAudioSessionEnumerator *list = NULL;
        int count = 0;
        if (SUCCEEDED(devices->Item(d, &dev)) && SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, NULL, (void **)&m)) &&
            SUCCEEDED(m->GetSessionEnumerator(&list)) && SUCCEEDED(list->GetCount(&count)))
            for (int i = 0; i < count; i++)
            {
                IAudioSessionControl *c = NULL;
                IAudioSessionControl2 *c2 = NULL;
                ISimpleAudioVolume *v = NULL;
                DWORD pid = 0;
                float was = 0;
                if (SUCCEEDED(list->GetSession(i, &c)) && SUCCEEDED(c->QueryInterface(__uuidof(IAudioSessionControl2), (void **)&c2)) &&
                    SUCCEEDED(c2->GetProcessId(&pid)) && pid == GetCurrentProcessId() &&
                    SUCCEEDED(c->QueryInterface(__uuidof(ISimpleAudioVolume), (void **)&v)) && SUCCEEDED(v->GetMasterVolume(&was)))
                {
                    found++;
                    if (fabs(was - target) > 0.005f)
                    {
                        HRESULT hr = v->SetMasterVolume(target, NULL);
                        static volatile LONG told;
                        if (InterlockedIncrement(&told) <= 10)
                            wl_log("sound: the game's volume in Windows' mixer (output %u, session %d) at %.0f%%: set to %.0f%% -> 0x%08lx", d, i,
                                   was * 100, target * 100, (unsigned long)hr);
                    }
                }
                if (v)
                    v->Release();
                if (c2)
                    c2->Release();
                if (c)
                    c->Release();
            }
        if (list)
            list->Release();
        if (m)
            m->Release();
        if (dev)
            dev->Release();
    }
    if (devices)
        devices->Release();
    return found;
}

// Kept so: the game's sessions appear when it plays, and its volume may come back (each second
// for a minute, then every 5 s)
static DWORD WINAPI chq2_session_volume(LPVOID)
{
    if (FAILED(CoInitializeEx(NULL, COINIT_MULTITHREADED)))
        return 0;
    IMMDeviceEnumerator *e = NULL;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void **)&e)))
    {
        wl_log("sound: Windows' mixer not reached: the game's volume left as it is");
        CoUninitialize();
        return 0;
    }
    int told = 0;
    for (int round = 0;; round++)
    {
        LONG percent = g_chq2Volume;
        if (percent)
        {
            int found = chq2_set_sessions(e, percent / 100.0f);
            if (found && !told++)
                wl_log("sound: the game's volume in Windows' mixer kept at %ld%% (SOUND_VOLUME; %d sessions)", percent, found);
        }
        Sleep(round < 60 ? 1000 : 5000);
    }
}

static void chq2_volume_apply(const char *value)
{
    int percent = value ? atoi(value) : 0;
    percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    if (percent != (int)g_chq2Volume)
        wl_log(percent ? "sound: the game's volume in Windows' mixer: %d%% (SOUND_VOLUME)" : "sound: the game's own volume (SOUND_VOLUME %d)", percent);
    InterlockedExchange(&g_chq2Volume, percent);
    static volatile LONG started;
    HANDLE t;
    if (percent && !InterlockedExchange(&started, 1) && (t = CreateThread(NULL, 0, chq2_session_volume, NULL, 0, NULL)) != NULL)
        CloseHandle(t);
}

static MMRESULT(WINAPI *owaveOutSetVolume)(HWAVEOUT, DWORD);
static MMRESULT WINAPI hwaveOutSetVolume(HWAVEOUT h, DWORD volume)
{
    static volatile LONG told;
    if (InterlockedIncrement(&told) <= 5)
        wl_log("sound: the game sets its volume (waveOutSetVolume) to %lu%% / %lu%%%s", (volume & 0xFFFF) * 100 / 0xFFFF,
               (volume >> 16) * 100 / 0xFFFF, g_chq2Volume ? ": left out (SOUND_VOLUME)" : "");
    if (g_chq2Volume)
        return MMSYSERR_NOERROR;
    return owaveOutSetVolume(h, volume);
}

static MMRESULT(WINAPI *omixerSetControlDetails)(HMIXEROBJ, LPMIXERCONTROLDETAILS, DWORD);
static MMRESULT WINAPI hmixerSetControlDetails(HMIXEROBJ mixer, LPMIXERCONTROLDETAILS details, DWORD flags)
{
    static volatile LONG told;
    if (InterlockedIncrement(&told) <= 5)
    {
        unsigned long first = details && details->paDetails && details->cbDetails >= sizeof(DWORD) ? *(const DWORD *)details->paDetails : 0;
        wl_log("sound: the game sets a mixer control (id %lu, first value %lu, flags 0x%lx)%s", details ? details->dwControlID : 0, first, flags,
               g_chq2Volume ? ": left out (SOUND_VOLUME)" : "");
    }
    if (g_chq2Volume)
        return MMSYSERR_NOERROR;
    return omixerSetControlDetails(mixer, details, flags);
}

static HRESULT(WINAPI *oDirectSoundCreate)(LPCGUID, LPDIRECTSOUND *, LPUNKNOWN);
static HRESULT WINAPI hDirectSoundCreate(LPCGUID device, LPDIRECTSOUND *out, LPUNKNOWN outer)
{
    HRESULT hr = oDirectSoundCreate(device, out, outer);
    static int hooked;
    if (SUCCEEDED(hr) && out && *out && !hooked++) // IDirectSound: CreateSoundBuffer 3, DuplicateSoundBuffer 5
    {
        wl_hook_code((*(void ***)*out)[3], (void *)hCreateSoundBuffer, (void **)&oCreateSoundBuffer, "IDirectSound::CreateSoundBuffer");
        wl_hook_code((*(void ***)*out)[5], (void *)hDuplicateSoundBuffer, (void **)&oDuplicateSoundBuffer, "IDirectSound::DuplicateSoundBuffer");
    }
    return hr;
}

static WlHook g_chq2Hooks[] = {
    WL_HOOK(L"dsound.dll", DirectSoundCreate),
    WL_HOOK(L"winmm.dll", waveOutSetVolume),
    WL_HOOK(L"winmm.dll", mixerSetControlDetails),
};

// ------------------------------------------------------------------------------
// Battle Gear 4's steering board on COM1 (as OpenParrot's TypeX2Generic.cpp gives it, GPL v3):
// 2-byte commands, each answered by 2 bytes. 0x20 (reset) → A0 00, and the position is no longer
// reported; 0x11 → the position, reported from then on for every command; 0x1F (motor off) → 1F 00
// while it is not reported; any other command → 8C A0 while it is not. The position: the steering
// 0..255 (left to right) as 1024..2044, big-endian (the car turns the way the wheel does, seen in a
// race). 0x0D is the motor's torque, 0x80 none, above it pushing left (a centering spring against
// the wheel turned right, seen in a race); the others set it up (logged).
// ------------------------------------------------------------------------------

static CRITICAL_SECTION g_wheelLock;
static unsigned char g_wheelOut[64], g_wheelCmd;
static int g_wheelCount, g_wheelReport, g_wheelHalf;

static void wheel_answer(unsigned char a, unsigned char b)
{
    if (g_wheelCount + 2 > (int)sizeof g_wheelOut)
        return;
    g_wheelOut[g_wheelCount++] = a;
    g_wheelOut[g_wheelCount++] = b;
}

// Valve Limit R drives the board as Battle Gear 3 does, the board making the forces from their
// parameters (BackForceFeeder's DRIVEBOARD.md, Taito board): 01 a constant torque (0x80 none,
// above to the left), 03 a spring, 05 and 06 a vibration's frequency (Hz) and amplitude; 02 and 04,
// friction and damper, are left out (the wheel's speed is not known). Played at each command (the
// game polls about 30 times a second). The spring's and the vibration's scales are guesses.
// Battle Gear 4 streams its own torque (0x0D) instead.
static void vlr_effects(unsigned char cmd, unsigned char arg)
{
    static int constant = 0x80, spring, sineHz, sineAmp;
    if (cmd == 0x01)
        constant = arg;
    else if (cmd == 0x03)
        spring = arg;
    else if (cmd == 0x05)
        sineHz = arg;
    else if (cmd == 0x06)
        sineAmp = arg;
    double left = (128 - wl_input_get(&g_inputs[IN_STEERING])) / 127.0; // the wheel, +1 at the left end
    double sine = sineHz && sineAmp ? sineAmp / 255.0 * sin(GetTickCount() * 0.001 * sineHz * 6.283185307179586) : 0;
    wl_ffb_set_parts((constant - 0x80) / 127.0, -left * spring / 64.0, 0, sine);
}

static void wheel_command(unsigned char cmd, unsigned char arg)
{
    static int logged;
    static unsigned char last[256];
    static int seen[256];
    if ((!seen[cmd] || last[cmd] != arg) && logged++ < 600)
        wl_log("steering board: command %02x %02x (steering %d)", cmd, arg, wl_input_get(&g_inputs[IN_STEERING]));
    seen[cmd] = 1;
    last[cmd] = arg;
    if (cmd == 0x0D) // the motor's torque, 0x80 none
        wl_ffb_set((arg - 0x80) / 127.0);
    if (g_vlimitr)
        vlr_effects(cmd, arg);
    if (cmd == 0x20)
    {
        g_wheelReport = 0;
        wheel_answer(0xA0, 0x00);
        return;
    }
    if (cmd == 0x11)
        g_wheelReport = 1;
    if (g_wheelReport)
    {
        int v = wl_input_get(&g_inputs[IN_STEERING]) * 4 + 1024;
        wheel_answer((unsigned char)(v >> 8), (unsigned char)v);
    }
    else if (cmd == 0x1F)
        wheel_answer(0x1F, 0x00);
    else
        wheel_answer(0x8C, 0xA0);
}

static BOOL wheel_write(const void *buffer, DWORD size, DWORD *written, LONGLONG offset)
{
    const unsigned char *p = (const unsigned char *)buffer;
    EnterCriticalSection(&g_wheelLock);
    for (DWORD i = 0; i < size; i++)
    {
        if (!g_wheelHalf)
            g_wheelCmd = p[i];
        else
            wheel_command(g_wheelCmd, p[i]);
        g_wheelHalf = !g_wheelHalf;
    }
    LeaveCriticalSection(&g_wheelLock);
    *written = size;
    return TRUE;
}

static BOOL wheel_read(void *buffer, DWORD size, DWORD *read, LONGLONG offset)
{
    EnterCriticalSection(&g_wheelLock);
    DWORD n = size < (DWORD)g_wheelCount ? size : (DWORD)g_wheelCount;
    memcpy(buffer, g_wheelOut, n);
    memmove(g_wheelOut, g_wheelOut + n, g_wheelCount - n);
    g_wheelCount -= n;
    LeaveCriticalSection(&g_wheelLock);
    *read = n;
    return TRUE;
}

static DWORD wheel_modem(void)
{
    return MS_CTS_ON | MS_DSR_ON;
}

static DWORD wheel_waiting(void)
{
    return (DWORD)g_wheelCount;
}

static WlVirtualDevice g_wheel = {"COM1", NULL, wheel_read, wheel_write, wheel_modem, wheel_waiting};

// Each JVS poll (OpenParrot's BG4General, BattleGear4InputMisc.cpp, GPL v3): once the game's
// screen +0x4e3668 has been 8, its pause flag +0x42d29c held at 1 (Tuned's addresses)
static void bg4_tick(void)
{
    static int stopPausing;
    if (g_bg4 != BG4_TUNED)
        return;
    if (*(volatile unsigned char *)0x8E3668 == 8)
        stopPausing = 1;
    if (stopPausing)
        *(volatile unsigned char *)0x82D29C = 1;
}

// Its options ([Game.bg4], the menu's "Options du jeu"): CABINET = PRO, the Professional
// edition's cabinet (wide monitor, clutch, H shifter), its second I/O board on the bus. The game counts the boards at each start (+0x60cb37, +0x600d8c):
// two, a "WIDE MONITOR & CLUTCH TYPE" cabinet (+0x50f464); after a change it rewrites its
// config.bin and closes once. HOLD_GEAR: the gear stays engaged once the shifter leaves it
// (OpenParrot's "Hold Gear", TypeX2Generic.cpp, GPL v3: the neutral's store at +0x8adff taken
// out), for shifters whose positions do not stay.

// The NESYS entry key's reader (Tuned), on the first JVS board: Taito's commands, answered as
// TeknoParrotUI's JvsPackageEmulator.cs does (GPL v3, teknogods), the lengths from the game's own
// (+0x2800c0 to +0x280219): 0x6A (8 bytes, the tag chosen), 0x6B (the tag's 44 bytes read: a
// space, the key's 7 characters, 0xFF, "W_OK" at the end), 0x6C (8 + 44 bytes written: taken),
// 0x6D (status 0), 0x6E, 0x6F, 0x70 (the tag's serial, its last byte not 0). The key's 7 bytes
// are read at each 0x6B from <game>\OpenParrot\KeyId.txt (its copy in the write folder first),
// as TeknoParrotUI does, the file the NESYS Revival Project's KeyManager keeps; without one, a key
// made as TeknoParrotUI makes it (two letters, T, four digits) is written there
// [Game.bg4] KEY_ID, the key's 7 characters given in the game's options (in place of KeyId.txt):
// letters and digits, the letters in capitals; empty while the option is empty or not 7 of them
static volatile char g_keyIdOption[8];

// At the start (a value refused is logged), then at each change in the menu (each key typed)
static void bg4_key_id_set(const char *value, int start)
{
    char v[8] = "";
    while (*value == ' ' || *value == '\t')
        value++;
    size_t n = strlen(value);
    while (n && (value[n - 1] == ' ' || value[n - 1] == '\t'))
        n--;
    int ok = n == 7;
    for (size_t i = 0; ok && i < 7; i++)
    {
        char c = value[i];
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        v[i] = c;
    }
    if (!ok)
        v[0] = 0;
    else if (memcmp((const char *)g_keyIdOption, v, 8))
        wl_log("game: NESYS entry key \"%s\" ([Game.bg4] KEY_ID)", v);
    if (!ok && n && start)
        wl_log("game: [Game.bg4] KEY_ID \"%.*s\" left aside: 7 letters or digits wanted", (int)(n < 32 ? n : 32), value);
    memcpy((char *)g_keyIdOption, v, 8);
}

static void bg4_key_id_apply(const char *value)
{
    bg4_key_id_set(value, 0);
}

// The real card reader ([Game.bg4] CARD_READER, nfcreader.cpp): an Aime card, a FeliCa or a badge put on
// it is a NESYS key. Its key comes from ArcServer ([Game.bg4] ARCSERVER, POST /rawthrills/bg4/key/<access
// code>, artemis-cs's Bg4Nesys.cs, the NESYS server that keeps the key's car), made here the same way when
// it cannot be reached: FNV-1a of the access code's 20 digits, 7 of "ABCDEFGHJKLMNPQRSTUVWXYZ23456789".
// The key in the reader is taken out, then the card's put in (KEY_ID's place)
static void bg4_key_of(const char *access, char key[8])
{
    static const char digits[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    unsigned long long h = 14695981039346656037ULL;
    for (const char *p = access; *p; p++)
        h = (h ^ (unsigned char)*p) * 1099511628211ULL;
    for (int i = 0; i < 7; i++)
    {
        key[i] = digits[h % 32];
        h /= 32;
    }
    key[7] = 0;
}

static int bg4_key_ask(const char *server, const char *access, char key[8])
{
    char host[256];
    strcpy_s(host, sizeof host, server);
    INTERNET_PORT port = 80;
    char *colon = strrchr(host, ':');
    if (colon)
        *colon = 0, port = (INTERNET_PORT)atoi(colon + 1);
    wchar_t whost[256], path[96];
    MultiByteToWideChar(CP_ACP, 0, host, -1, whost, 256);
    _snwprintf_s(path, _TRUNCATE, L"/rawthrills/bg4/key/%S", access);
    int ok = 0;
    HINTERNET s = WinHttpOpen(L"windowsloader", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET c = s ? WinHttpConnect(s, whost, port, 0) : NULL;
    HINTERNET r = c ? WinHttpOpenRequest(c, L"POST", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0) : NULL;
    if (r)
    {
        WinHttpSetTimeouts(r, 3000, 3000, 5000, 5000);
        DWORD code = 0, len = sizeof code, got = 0;
        char body[16] = "";
        if (WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, NULL) &&
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &len, WINHTTP_NO_HEADER_INDEX) &&
            code == 200 && WinHttpReadData(r, body, sizeof body - 1, &got) && got >= 7)
        {
            ok = 1;
            for (int i = 0; i < 7; i++)
                ok &= (body[i] >= 'A' && body[i] <= 'Z') || (body[i] >= '0' && body[i] <= '9');
            if (ok)
                memcpy(key, body, 7), key[7] = 0;
        }
    }
    if (r)
        WinHttpCloseHandle(r);
    if (c)
        WinHttpCloseHandle(c);
    if (s)
        WinHttpCloseHandle(s);
    return ok;
}

static DWORD WINAPI bg4_card_thread(LPVOID)
{
    char server[256] = "";
    wl_game_option("ARCSERVER", server, sizeof server);
    unsigned last = 0;
    for (;;)
    {
        Sleep(100);
        WlNfcCard card;
        if (!wl_nfc_card(&card) || card.serial == last)
            continue;
        last = card.serial;
        char access[21], key[8];
        wl_nfc_access_digits(&card, access);
        int asked = server[0] && bg4_key_ask(server, access, key);
        if (!asked)
            bg4_key_of(access, key);
        wl_log("game: card %s: NESYS entry key \"%s\" (%s)", access, key,
               asked ? "from ArcServer" : server[0] ? "ArcServer not reached, made here" : "made here, ARCSERVER empty");
        if (g_entryKey && !memcmp((const char *)g_keyIdOption, key, 8))
            continue;
        // the key in the reader taken out, long enough for the game to see it, then this one put in
        if (g_entryKey)
        {
            g_entryKey = 0;
            Sleep(1500);
        }
        memcpy((char *)g_keyIdOption, key, 8);
        g_entryKey = 1;
        wl_log("game: NESYS entry key \"%s\" put in the reader (card)", key);
    }
}

static void bg4_key_id(unsigned char id[7])
{
    if (g_keyIdOption[0])
    {
        memcpy(id, (const char *)g_keyIdOption, 7);
        return;
    }
    static unsigned char made[7];
    wchar_t path[MAX_PATH], buf[MAX_PATH * 2];
    GetModuleFileNameW(NULL, path, MAX_PATH);
    wchar_t *slash = wcsrchr(path, L'\\');
    if (slash)
        wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - path), L"OpenParrot\\KeyId.txt");
    wl_busy_enter();
    // The game folder's first (the KeyManager's), then the one windowsloader made in the write folder
    DWORD got = 0;
    for (int pass = 0; pass < 2 && got != 7; pass++)
    {
        const wchar_t *from = pass ? wl_files_write_path(path, buf, MAX_PATH * 2) : path;
        if (pass && !wcscmp(from, path))
            break;
        got = 0;
        HANDLE h = CreateFileW(from, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE)
        {
            ReadFile(h, id, 7, &got, NULL);
            CloseHandle(h);
        }
    }
    static char last[8];
    if (got == 7)
    {
        if (memcmp(last, id, 7))
            wl_log("game: NESYS entry key \"%.7s\" (OpenParrot\\KeyId.txt)", (const char *)id);
        memcpy(last, id, 7);
        wl_busy_leave();
        return;
    }
    if (!made[0])
    {
        srand(GetTickCount());
        made[0] = (unsigned char)('A' + rand() % 26), made[1] = (unsigned char)('A' + rand() % 26), made[2] = 'T';
        for (int i = 3; i < 7; i++)
            made[i] = (unsigned char)('0' + rand() % 10);
        const wchar_t *to = wl_files_write_path(path, buf, MAX_PATH * 2);
        wchar_t dir[MAX_PATH * 2];
        wcscpy_s(dir, MAX_PATH * 2, to);
        wchar_t *end = wcsrchr(dir, L'\\');
        if (end && !wl_files_write_refused(to))
            *end = 0, CreateDirectoryW(dir, NULL);
        DWORD put = 0;
        HANDLE h = wl_files_write_refused(to) ? INVALID_HANDLE_VALUE : CreateFileW(to, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
        if (h != INVALID_HANDLE_VALUE)
        {
            WriteFile(h, made, 7, &put, NULL);
            CloseHandle(h);
        }
        wl_log("game: NESYS entry key: no OpenParrot\\KeyId.txt, \"%.7s\" made%s", (const char *)made, put == 7 ? ", written there" : " (not written)");
    }
    memcpy(id, made, 7);
    wl_busy_leave();
}

static int bg4_key_reader(const unsigned char *p, int n, unsigned char *r, int *k)
{
    static int logged[0x20];
    int c = p[0], used;
    switch (c)
    {
    case 0x65: // one byte; its report and A0, the real board's (TeknoParrotUI): the reader's replies
               // after it, in the same packet, read one byte off without it ("KEY ID: ERROR:READ")
        if (n < 2)
            return 0;
        r[(*k)++] = 0x01;
        r[(*k)++] = 0xA0;
        return 2;
    case 0x6A:
        used = 9;
        break;
    case 0x6C:
        used = 53;
        break;
    case 0x6B:
    case 0x6D:
    case 0x6E:
    case 0x6F:
    case 0x70:
        used = 1;
        break;
    default:
        return 0;
    }
    if (n < used)
        return 0;
    r[(*k)++] = 0x01;
    if (c == 0x6B)
    {
        unsigned char *tag = r + *k;
        memset(tag, 0xFF, 44);
        tag[0] = 0x20;
        bg4_key_id(tag + 1);
        memcpy(tag + 40, "W_OK", 4);
        *k += 44;
    }
    else if (c == 0x6D)
        r[(*k)++] = 0x00;
    else if (c == 0x70)
    {
        static const unsigned char serial[8] = {0, 0, 0, 0, 0, 0, 0, 0x09};
        memcpy(r + *k, serial, 8);
        *k += 8;
    }
    if (logged[c - 0x60]++ < 3)
    {
        if (c == 0x6C)
            wl_log_hex("jvs: entry key reader, tag written (0x6c):", p + 9, 44);
        else
            wl_log("jvs: entry key reader, command %02x answered", c);
    }
    return used;
}

// NESYS (Tuned): its client (+0x20ac40) posts HTTP/1.0 requests (/giant_baba/cgi-bin/bg4sv.kgr,
// "Host: siru4cc.battlegear.net", "User-Agent: BG4KYOUTAI", binary) from one connect (+0x20adfc),
// to siru4cc.battlegear.net:80 (172.18.18.8, the arcade's NESYS router, its default), a name that
// still resolves to 210.148.144.82, where nothing answers. [Game.bg4] NESYS_SERVER =
// host[:port] (80 by default) sends each of them to that server, past the refusal of any address
// off the PC (system.cpp) and the link's; 124.146.156.106 by default. OFF or empty: refused as before,
// NESYS offline
static int g_bg4NesysType; // NESYS_SERVER set: the NETWORK SETTING TYPE made 1 at each read of the settings (bg4_load)
static void bg4_load_hook(void);

static void bg4_nesys(void)
{
    char v[WL_OPTION_VALUE_SIZE];
    wl_game_option("NESYS_SERVER", v, sizeof v);
    char *s = v;
    while (*s == ' ' || *s == '\t')
        s++;
    for (char *e = s + strlen(s); e > s && (e[-1] == ' ' || e[-1] == '\t'); *--e = 0)
        ;
    if (!*s || !_stricmp(s, "OFF"))
    {
        wl_log("game: NESYS_SERVER = %s: NESYS offline", *s ? s : "(empty)");
        return;
    }
    static const unsigned char connectWas[5] = {0xE8, 0x07, 0xD7, 0x08, 0x00}; // call connect (its thunk)
    if (memcmp((void *)0x60ADFC, connectWas, sizeof connectWas))
    {
        wl_log("game: NESYS_SERVER = %s: the NESYS client's connect (+0x20adfc) not found, NESYS stays offline", s);
        return;
    }
    unsigned port = 80;
    char *colon = strrchr(s, ':');
    if (colon)
    {
        char *end;
        unsigned long p = strtoul(colon + 1, &end, 10);
        if (*end || !p || p > 65535)
        {
            wl_log("game: NESYS_SERVER = %s: the port is not a number from 1 to 65535, NESYS stays offline", s);
            return;
        }
        port = (unsigned)p;
        *colon = 0;
    }
    unsigned ip;
    if (!wl_netenv_resolve(s, &ip))
    {
        wl_log("game: NESYS_SERVER = %s: not found (DNS), NESYS stays offline", s);
        return;
    }
    wl_system_game_server((void *)0x60AE01, ip, (unsigned short)port, "NESYS");
    g_bg4NesysType = 1;
    bg4_load_hook();
    // Its network's check at the start ("通信初期化中"): the cabinet must hear its own broadcast
    // (UDP 8821, [0x8deb10] at +0xa107d), else "サーバーへの通信：無効", error 1, and NESYS stays
    // off. Without LINK (which sends it to each PC, this one too) it comes back on 127.0.0.1
    if (!wl_link_count())
    {
        wl_system_loopback_broadcast(1);
        wl_log("game: NESYS: its broadcast (UDP 8821) heard by itself on 127.0.0.1, for its network's check");
    }
    wl_log("game: NESYS: the game's server at %s, %u.%u.%u.%u:%u ([Game.bg4] NESYS_SERVER)", s, ip >> 24, ip >> 16 & 255,
           ip >> 8 & 255, ip & 255, port);
}

// Battle Gear 4's link (link.h, [Game.bg4] / [Game.bg4eng] LINK), both editions, 4 cabinets, the
// two editions apart (their packets' magic differ): each cabinet broadcasts its state (432 bytes
// each frame, UDP 8821, to x.y.z.255 of its first card's first address), must hear its own, and
// opens TCP 9573 to the others' addresses read in those packets; its MACHINE NO (the test menu's
// NETWORK SETTING, D:\config.bin) is its place in LINK, set after each read of its settings
// (Tuned +0x11c980, the first edition +0xe4870). [Game.bg4] CABINET is Tuned's cabinet type
// (STANDARD / PRO): the place is LINK's, from the PC's address
// The same read gives Tuned's NETWORK SETTING TYPE (D:\config.bin +0xbc, [0x816620], its copy
// [0x8d0b30]): 0 keeps NESYS off altogether (the network's start, +0xa112b, sends nothing), any
// other value lets the game ask its server. With NESYS_SERVER set (bg4_nesys), a TYPE of 0 is made 1
static int(__fastcall *oBg4Load)(void *self, void *edx);
static volatile WORD *g_bg4Machine;
static volatile DWORD *g_bg4MachineCopy;
static int g_bg4Linked;
static int __fastcall bg4_load(void *self, void *edx)
{
    int r = oBg4Load(self, edx);
    if (g_bg4Linked && wl_link_count() && wl_link_cabinet() <= 4)
    {
        *g_bg4Machine = (WORD)(wl_link_cabinet() - 1);
        *g_bg4MachineCopy = (DWORD)(wl_link_cabinet() - 1);
    }
    if (g_bg4NesysType)
    {
        volatile DWORD *type = (volatile DWORD *)0x816620, *copy = (volatile DWORD *)0x8D0B30;
        static DWORD told = 0xFFFFFFFF;
        if (told != *type)
            wl_log("game: NESYS: the test menu's NETWORK SETTING TYPE is %lu (its copy %lu)%s", (unsigned long)*type, (unsigned long)*copy,
                   *type ? "" : ": made 1, NESYS on ([Game.bg4] NESYS_SERVER)");
        told = *type;
        if (!*type)
            *type = *copy = 1;
    }
    return r;
}

// The settings' read hooked once, for the link or NESYS (or both)
static void bg4_load_hook(void)
{
    static int done;
    if (done++)
        return;
    int tuned = g_bg4 == BG4_TUNED;
    static const unsigned char tunedWas[8] = {0x53, 0x56, 0x57, 0x68, 0xA0, 0xCD, 0x76, 0x00}, firstWas[8] = {0x55, 0x56, 0x57, 0x68, 0x68, 0x09, 0x73, 0x00};
    void *load = (void *)(ULONG_PTR)(tuned ? 0x51C980 : 0x4E4870);
    g_bg4Machine = (volatile WORD *)(ULONG_PTR)(tuned ? 0x8D0B34 : 0x82FAAC);
    g_bg4MachineCopy = (volatile DWORD *)(ULONG_PTR)(tuned ? 0x8DEB0C : 0x83DA8C);
    if (!memcmp(load, tuned ? tunedWas : firstWas, 8))
        wl_hook_code(load, (void *)bg4_load, (void **)&oBg4Load, "its settings' read: MACHINE NO from LINK, NESYS's TYPE");
}

static void bg4_link(void)
{
    if (!wl_link_settings(GetModuleHandleW(NULL)))
        return;
    if (wl_link_cabinet() > 4)
    {
        wl_log("game: Battle Gear 4 links 4 cabinets at most: this one, LINK's %d, stays as its test menu says", wl_link_cabinet());
        return;
    }
    g_bg4Linked = 1;
    bg4_load_hook();
    wl_log("game: Battle Gear 4 linked: MACHINE NO %d", wl_link_cabinet());
}

// The Pro cabinet's settings and saves apart (WRITE_DIR\bg4pro): the game keeps its cabinet type
// in its config.bin, rewrites it and closes when the boards it counts differ. Pro and Standard in
// one folder (the same game.exe, CABINET apart), each start after a change of cabinet closed by
// itself 3.5 s in
static const char *bg4_write_name(void)
{
    char v[32];
    wl_game_option("CABINET", v, sizeof v);
    return _stricmp(v, "PRO") ? NULL : "bg4pro";
}

static void bg4_settings(void)
{
    bg4_link();
    bg4_nesys();
    g_jvs.vendor = bg4_key_reader;
    g_entryKey = wl_game_option_bool("ENTRY_KEY");
    wl_log("game: NESYS entry key reader on the JVS board, the key %s ([Game.bg4] ENTRY_KEY = %s)",
           g_entryKey ? "in it at the start" : "out of it at the start", g_entryKey ? "true" : "false");
    char id[WL_OPTION_VALUE_SIZE];
    wl_game_option("KEY_ID", id, sizeof id);
    bg4_key_id_set(id, 1);
    if (g_bg4 == BG4_TUNED && wl_nfc_mode() != WL_NFC_EMULATED)
    {
        wl_log("game: NESYS entry keys from the cards put on the PC's reader ([Game.bg4] CARD_READER)");
        CloseHandle(CreateThread(NULL, 0, bg4_card_thread, NULL, 0, NULL));
    }
    char v[32];
    wl_game_option("SPEAKERS", v, sizeof v);
    g_bg4Cabinet71 = _stricmp(v, "STEREO") != 0;
    wl_log("game: sound %s ([Game.bg4] SPEAKERS = %s)", g_bg4Cabinet71 ? "on the cabinet's 7.1 speakers, mixed down by Windows" : "told stereo", v);
    wl_game_option("CABINET", v, sizeof v);
    if (_stricmp(v, "PRO"))
        return;
    g_pro = 1;
    wl_jvs_add_node(&g_jvsPro);
    wl_log("game: Battle Gear 4 Pro's cabinet");
    if (wl_game_option_bool("HOLD_GEAR"))
    {
        static const unsigned char neutral[10] = {0xC7, 0x81, 0x60, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
        static const unsigned char nops[10] = {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
        wl_patch_code((void *)0x48ADFF, neutral, nops, 10, "hold gear");
    }
}

// D1GP's wheel: a DirectInput force feedback wheel the game finds by its product name, the
// cabinet's Immersion one ("<product name>.txt" beside the game maps its buttons and axes, the
// copy's every entry 0); its motor is driven by Immersion's effects (IFC23.dll, data/game.ifr)
static void d1gp_wheel(unsigned short axes[WL_VDINPUT_AXES], unsigned char *buttons)
{
    axes[0] = (unsigned short)(wl_input_get(&g_inputs[IN_STEERING]) * 257);
    axes[1] = (unsigned short)(wl_input_get(&g_inputs[IN_GAS]) * 257);
    axes[2] = (unsigned short)(wl_input_get(&g_inputs[IN_BRAKE]) * 257);
}

// VID and PID made up
static const WlVirtualJoystick g_d1gpWheel = {"Immersion TouchSense Steering Wheel", 0x0001, 0x0001, 16, d1gp_wheel, 1};

static int exists(const wchar_t *dir, const wchar_t *name)
{
    wchar_t path[MAX_PATH];
    swprintf(path, MAX_PATH, L"%s%s", dir, name);
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

// Wacky Races' settings from wr.ini, by name (a number): LINKID, the cabinet's network ID less one
// (the test menu's NETWORK-ID otherwise), is 0 when the file has none, LINK's place less one when
// linked (link.h, [Game.wacky] LINK: cabinet 1 hosts)
static int(__cdecl *oWackySetting)(const char *name, int *value);
static int __cdecl wacky_setting(const char *name, int *value)
{
    int found = oWackySetting(name, value);
    if (!found && !strcmp(name, "LINKID"))
    {
        *value = wl_link_count() ? wl_link_cabinet() - 1 : 0;
        return 1;
    }
    return found;
}

// Its text settings (a pointer to the value, NULL none): HOSTADDR, the address the others connect
// to, LINK's first PC when linked; the game's own otherwise is 192.168.66.110, which it gives the
// PC itself (AddIPAddress, refused: system.cpp)
static char *(__cdecl *oWackyText)(const char *name);
static char *__cdecl wacky_text(const char *name)
{
    char *found = oWackyText(name);
    static char host[20];
    if (!found && wl_link_count() && !strcmp(name, "HOSTADDR") && wl_link_address(1, host, sizeof host))
        return host;
    return found;
}

// Wacky Races' password, for one player: 12 hex digits ("%02X%02X-%02X%02X-%02X%02X", +0x80990) the
// game shows when a game ends (made by +0x7db50 from the player's record at 0x81ba8d0: its points,
// the cars and stages won, its name of 5 letters at +4, written in the password when there is one)
// and asks at the start of the next ("PASSWORD INPUT FOR SINGLE PLAYER GAME", +0x79dd0: the 12
// digits on a grid of keys, the wheel and START, then the name; +0x7dab0 decodes them). Here the
// Aime card keeps it (rtprofiles.cpp: the card's file RuntimeData\Profiles\<PIN>.txt, PASSWORD= and
// NAME=, on ArcServer as "wacky"):
// - on the car's choice, the card opens the entry as the player would (the lever held puts the
//   cursor on ENTER PASSWORD, +0x7af9e; START there opens it): the card put up to WACKY_CARD_WAIT
//   before, or during the choice
// - when the game asks the password, the card's password and name are put in the entry and decoded
//   as the game does (its "OK" shown): nothing to type. A card with no password yet: the game's new
//   player (the entry left to the player, who may also type one)
// - the password the game gives at the end of each game of that player (continues included) saved
//   for the card, until the game's record is cleared for the next player (+0x7da80)
#define WACKY_ENTRY_STATE ((volatile int *)0x81B9C2C) // 0 the password, 1 the name, 2 OK, 3 wrong, 4 bad name, 5 skipped, 6 done
#define WACKY_ENTRY_TIME ((volatile int *)0x81B9C10)  // the entry's time left, in frames (0: no entry)
#define WACKY_ENTRY_SHOWN ((volatile int *)0x81B9C30) // frames the current message is shown
#define WACKY_PASSWORD ((char *)0x81B9C4C)            // the 12 digits typed, '_' none
#define WACKY_PASSWORD_AT ((volatile int *)0x81B9C5C)
#define WACKY_NAME_TYPED ((char *)0x81B9C42) // the 5 letters typed, '_' none
#define WACKY_NAME_AT ((volatile int *)0x81B9C48)
#define WACKY_NAME ((char *)0x81B9C3C)               // the name decoded with (its text)
#define WACKY_RECORD_NAME ((const char *)0x81BA8D4) // the record's name
#define WACKY_GAME_STATE ((volatile int *)0x81BA848)  // 0xb the player's choices (+0x7ab50)
#define WACKY_CHOICE_STATE ((volatile int *)0x81B9B98) // 2 the car's choice, 3 the password's entry
#define WACKY_CAR ((volatile int *)0x81B9BA8)          // the car chosen, -1 ENTER PASSWORD
#define WACKY_LEVER_HELD ((volatile int *)0x81B9C1C)   // the lever holding the cursor on ENTER PASSWORD
#define WACKY_RECORD_LOADED ((volatile int *)0x81BA908)
static const DWORD WACKY_CARD_WAIT = 60000;
static int(__cdecl *oWackyEntry)(void);
static char *(__cdecl *oWackyPassword)(void);
static void(__cdecl *oWackyClear)(void);
static int(__cdecl *const wackyDecode)(const char *password, const char *name) = (int(__cdecl *)(const char *, const char *))0x47DAB0;
static char g_wackyPin[16];      // the card of the player now, its password saved; empty none
static unsigned long g_wackyUsed; // the card put (its time) last used
static DWORD g_wackyEntryAt, g_wackyFrameAt;

static int wacky_card_held(void)
{
    return wl_input_get(&g_inputs[IN_CARD]) != 0;
}

// The keys the card presses (with the board's reports): on the car's choice, while the entry is
// open to the player (its time left, no record yet), a card not used yet holds the lever, then
// presses START once the cursor is on ENTER PASSWORD (never on a car); a card with no password yet
// is a new player's, the choice left to the player
static int wacky_card_password(const char *pin, char *password, char *name);
static void wacky_card_keys(int *lever, int *start)
{
    static DWORD pressAt, onPassword;
    static unsigned long checked;
    static int has;
    if (!oWackyEntry)
        return;
    DWORD now = GetTickCount();
    char pin[16];
    unsigned long since = 0;
    int open = *WACKY_GAME_STATE == 0xb && *WACKY_CHOICE_STATE == 2 && *WACKY_ENTRY_TIME > 0 && !*WACKY_RECORD_LOADED;
    if (!open || !wl_rtprofiles_card(pin, sizeof pin, &since) || since == g_wackyUsed || now - since > WACKY_CARD_WAIT)
    {
        pressAt = onPassword = 0;
        return;
    }
    if (since != checked)
    {
        char password[13], name[6];
        checked = since;
        has = wacky_card_password(pin, password, name);
    }
    if (!has)
    {
        // a new player: the game the card's, its password saved at the end
        g_wackyUsed = since;
        strcpy_s(g_wackyPin, sizeof g_wackyPin, pin);
        wl_log("game: Wacky Races: card %s, no password yet: a new player (its password saved at the end)", pin);
        return;
    }
    if (!pressAt)
        pressAt = now;
    DWORD t = now - pressAt;
    if (t >= 2500)
    {
        pressAt = onPassword = 0; // not opened: again
        return;
    }
    *lever = t < 1500;
    if (*lever && *WACKY_CAR == -1 && *WACKY_LEVER_HELD)
    {
        if (!onPassword)
            onPassword = now;
        *start = now - onPassword >= 150 && now - onPassword < 300;
    }
}

// The card's password (12 digits) and name (5 letters at most) from its file: 0 none
static int wacky_card_password(const char *pin, char *password, char *name)
{
    unsigned long size = 0;
    unsigned char *data = wl_rtprofiles_load(pin, &size);
    if (!data)
        return 0;
    data[size] = 0; // room for it (rtprofiles.cpp's read_file)
    const char *p = strstr((const char *)data, "PASSWORD="), *q = strstr((const char *)data, "NAME=");
    int digits = 0, letters = 0;
    for (p = p ? p + 9 : ""; *p && *p != '\r' && *p != '\n' && digits < 12; p++)
        if ((*p >= '0' && *p <= '9') || (*p >= 'A' && *p <= 'F'))
            password[digits++] = *p;
    password[digits] = 0;
    for (q = q ? q + 5 : ""; *q && *q != '\r' && *q != '\n' && letters < 5; q++)
        name[letters++] = *q;
    name[letters] = 0;
    free(data);
    return digits == 12;
}

static int __cdecl wacky_entry(void)
{
    DWORD now = GetTickCount();
    if (now - g_wackyFrameAt > 1000)
        g_wackyEntryAt = now; // a new entry
    g_wackyFrameAt = now;
    char pin[16];
    unsigned long since = 0;
    if (*WACKY_ENTRY_STATE == 0 && *WACKY_ENTRY_TIME > 0 && wl_rtprofiles_card(pin, sizeof pin, &since) && since != g_wackyUsed &&
        (now - since <= WACKY_CARD_WAIT || (long)(since - g_wackyEntryAt) >= 0))
    {
        g_wackyUsed = since;
        strcpy_s(g_wackyPin, sizeof g_wackyPin, pin);
        char password[13], name[6];
        if (!wacky_card_password(pin, password, name))
            wl_log("game: Wacky Races: card %s, no password yet: a new player (its password saved at the end)", pin);
        else
        {
            memcpy(WACKY_PASSWORD, password, 12);
            memset(WACKY_NAME_TYPED, '_', 5);
            memcpy(WACKY_NAME_TYPED, name, strlen(name));
            strcpy_s(WACKY_NAME, 6, name);
            *WACKY_PASSWORD_AT = 11;
            *WACKY_NAME_AT = 4;
            if (wackyDecode(WACKY_PASSWORD, WACKY_NAME))
            {
                *WACKY_ENTRY_SHOWN = 0;
                *WACKY_ENTRY_STATE = 2; // "OK", as the entry's end does
                wl_log("game: Wacky Races: card %s, its password %.12s (%s) entered", pin, password, name[0] ? name : "no name");
            }
            else
                wl_log("game: Wacky Races: card %s, its password %.12s (%s) refused by the game: left to the player", pin, password, name);
        }
    }
    return oWackyEntry();
}

static char *__cdecl wacky_password(void)
{
    char *text = oWackyPassword();
    if (g_wackyPin[0] && text)
    {
        char name[6] = "", file[64];
        for (int i = 0; i < 5 && WACKY_RECORD_NAME[i] > ' ' && WACKY_RECORD_NAME[i] < 0x7f; i++)
            name[i] = WACKY_RECORD_NAME[i], name[i + 1] = 0;
        int n = snprintf(file, sizeof file, "PASSWORD=%.14s\r\nNAME=%s\r\n", text, name);
        int ok = wl_rtprofiles_save(g_wackyPin, file, (unsigned long)n);
        wl_log("game: Wacky Races: the password %.14s (%s) %s for card %s", text, name[0] ? name : "no name", ok ? "saved" : "NOT saved", g_wackyPin);
    }
    return text;
}

static void __cdecl wacky_clear(void)
{
    oWackyClear();
    g_wackyPin[0] = 0; // the next player's
}

// Linked (Wacky Races, Valve Limit R: cabinets 1 to 4, their NETWORK-ID; D1GP, Chase H.Q. 2: 1 and 2)

static void wacky_settings(void)
{
    if (wl_link_settings(GetModuleHandleW(NULL)))
        wl_log("game: Wacky Races linked: NETWORK-ID %d (%s)", wl_link_cabinet(), wl_link_cabinet() == 1 ? "it hosts the race" : "it joins cabinet 1");
    if (oWackyEntry && oWackyPassword && oWackyClear)
    {
        wl_rtprofiles_files(L".txt", NULL, NULL);
        wl_rtprofiles_start("wacky", NULL, wacky_card_held);
    }
}

// Chase H.Q. 2's link: DirectPlay (Windows' dpnet.dll), 2 cabinets, UDP 13400 (chq2.ini's LINKPORTR
// for the host, LINKPORTS for the client). Its network ID (bits 17-18 of its settings word, +0x130bf28;
// chq2.ini's LINKHOST 1 makes it 0, 0 makes it 1) chooses at start ("NETWORK CHECKING ...", +0x65bf0):
// 0 hosts the session, the others connect to HOSTADDR (192.168.65.110 by default, the address it gives
// the host's PC: AddIPAddress, refused) and host themselves when it does not answer. chq2.ini read by
// the same functions as Wacky Races' wr.ini (+0x1fa0 a number, +0x1f30 a text). Linked, LINKHOST is 1
// on cabinet 1 only, HOSTADDR LINK's first PC, and the network ID LINK's place less one
#define CHQ2_SETTINGS ((volatile DWORD *)0x170BF28)
static int(__cdecl *oChq2Setting)(const char *name, int *value);
static int __cdecl chq2_setting(const char *name, int *value)
{
    if (wl_link_count() && !strcmp(name, "LINKHOST"))
    {
        *value = wl_link_cabinet() == 1;
        return 1;
    }
    return oChq2Setting(name, value);
}

static char *(__cdecl *oChq2Text)(const char *name);
static char *__cdecl chq2_text(const char *name)
{
    static char host[16];
    if (wl_link_count() && !strcmp(name, "HOSTADDR") && wl_link_address(1, host, sizeof host))
        return host;
    return oChq2Text(name);
}

static int(__fastcall *oChq2Network)(void *self, void *edx);
static int __fastcall chq2_network(void *self, void *edx)
{
    if (wl_link_count())
        *CHQ2_SETTINGS = (*CHQ2_SETTINGS & ~0x60000u) | (DWORD)((wl_link_cabinet() - 1) & 3) << 17;
    DWORD id = *CHQ2_SETTINGS >> 17 & 3, start = GetTickCount();
    wl_log("game: Chase H.Q. 2's network check, network ID %lu (%s)", id, id ? "it connects to the host" : "it hosts");
    int r = oChq2Network(self, edx);
    wl_log("game: Chase H.Q. 2's network check -> %d (%s) after %lu ms", r,
           r == 2   ? "connected to the host"
           : r == 1 ? "hosting (alone, or waiting for the others)"
                    : "no session",
           GetTickCount() - start);
    return r;
}

static void chq2_settings(void)
{
    char v[16];
    wl_game_option("FFB_STRENGTH", v, sizeof v);
    chq2_strength_apply(v);
    wl_game_option("FFB_AVERAGE", v, sizeof v);
    chq2_average_apply(v);
    wl_game_option("FFB_DAMPER", v, sizeof v);
    chq2_damper_apply(v);
    wl_game_option("SOUND_VOLUME", v, sizeof v);
    chq2_volume_apply(v);
    wl_game_option("SOUND_GAIN", v, sizeof v);
    chq2_gain_apply(v);
    if (wl_link_settings(GetModuleHandleW(NULL)))
        wl_log("game: Chase H.Q. 2 linked: cabinet %d (%s)", wl_link_cabinet(), wl_link_cabinet() == 1 ? "it hosts the race" : "it joins cabinet 1");
}

// D1GP's link: DirectPlay (Windows' dpnet.dll), 2 cabinets, UDP 55555, the client finding the host
// by a broadcast. Who hosts is its test menu's NETWORK CONFIGURATION (d:\config00.bin, HOST by
// default on each): linked, cabinet 1 hosts and 2 is the client, whatever the menu says (its
// choice, +0x84cb9: the jump to the client's search, never taken or always)
// Its network's own messages ("I'm client!", "error: msConnectHost()"), printed by a function
// left empty in its build (+0xa87c0, a ret): logged. Its connection to the host (+0x84ac0, after
// the host is found) logged with its result and its time
static void __cdecl d1gp_print(const char *format, ...)
{
    static volatile LONG logged;
    static char last[256];
    if (!format || logged > 300)
        return;
    char line[256];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    size_t n = strlen(line);
    while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
        line[--n] = 0;
    if (!strcmp(line, last)) // its retries, each the same
        return;
    snprintf(last, sizeof last, "%s", line);
    InterlockedIncrement(&logged);
    wl_log("game: D1GP says \"%s\"", line);
}

static int(__cdecl *oD1gpConnect)(void);
static int __cdecl d1gp_connect(void)
{
    wl_log("game: D1GP connects to the host it found (DirectPlay Connect, synchronous)");
    DWORD start = GetTickCount();
    int r = oD1gpConnect();
    wl_log("game: D1GP's connection -> 0x%08X after %lu ms", (unsigned)r, GetTickCount() - start);
    return r;
}

// Its settings' read (d:\config00.bin, +0xa4120) and their factory values (+0xa3fa0, which its start
// also sets when the file is not there: a new write folder): linked, CONNECTION METHOD (+0x5e of its
// settings, 0 HOST, 1 CLIENT) is LINK's (cabinet 1 hosts) after each, and when Mode Select asks.
// Mode Select offers LINK BATTLE only when the other cabinet says the other method (+0x8e6e0): both
// HOST by default, it never did
static void d1gp_method(void)
{
    if (wl_link_count())
        *(volatile short *)0x629086 = (short)(wl_link_cabinet() == 1 ? 0 : 1);
}

static int(__cdecl *oD1gpSettingsRead)(void);
static int __cdecl d1gp_settings_read(void)
{
    int r = oD1gpSettingsRead();
    d1gp_method();
    return r;
}

static void(__cdecl *oD1gpFactory)(void);
static void __cdecl d1gp_factory(void)
{
    oD1gpFactory();
    d1gp_method();
}

// Mode Select's conditions for LINK BATTLE (+0x98768): 2 players or more (+0x852d0: the players
// DirectPlay made, [+0x21f610], with [+0x21f5f5] 0), the other cabinet's word (+0x226ef0, received
// with its method, +0x93c84) not 0, +0x226de4 0, and the other cabinet's method (+0x1fea10) not this
// one's (+0x229086): logged when they change, as Mode Select asks
static int(__cdecl *oD1gpPlayers)(void);
static int __cdecl d1gp_players(void)
{
    d1gp_method();
    int r = oD1gpPlayers();
    ULONG_PTR caller = (ULONG_PTR)WL_CALLER;
    if (caller == 0x49876D)
    {
        static int last[6] = {-1, -1, -1, -1, -1, -1};
        int now[6] = {r, *(volatile int *)0x626EF0, *(volatile unsigned char *)0x626DE4, *(volatile int *)0x5FEA10, *(volatile short *)0x629086,
                      *(volatile unsigned char *)0x61F5F5};
        static volatile LONG logged;
        if (memcmp(now, last, sizeof now) && InterlockedIncrement(&logged) <= 40)
        {
            memcpy(last, now, sizeof now);
            wl_log("game: D1GP's Mode Select: players %d, the other's word %d, flag %d, the other's method %d, this one's %d, "
                   "players' flag %d (LINK BATTLE: players 2+, word not 0, flag 0, methods different)",
                   now[0], now[1], now[2], now[3], now[4], now[5]);
        }
    }
    return r;
}

static void d1gp_settings(void)
{
    if (!wl_link_settings(GetModuleHandleW(NULL)))
        return;
    static const unsigned char printWas[5] = {0xC3, 0xCC, 0xCC, 0xCC, 0xCC};
    unsigned char jump[5] = {0xE9};
    LONG to = (LONG)((ULONG_PTR)d1gp_print - (0x4A87C0 + 5));
    memcpy(jump + 1, &to, 4);
    wl_patch_code((void *)0x4A87C0, printWas, jump, sizeof jump, "its network's messages logged");
    static const unsigned char playersWas[5] = {0xE8, 0x3B, 0xFB, 0xFF, 0xFF};
    if (!memcmp((void *)0x4852D0, playersWas, sizeof playersWas))
        wl_hook_code((void *)0x4852D0, (void *)d1gp_players, (void **)&oD1gpPlayers, "its players' count (+0x852d0), Mode Select's conditions logged");
    static const unsigned char factoryWas[6] = {0x53, 0x68, 0x98, 0x00, 0x00, 0x00};
    if (!memcmp((void *)0x4A3FA0, factoryWas, sizeof factoryWas))
        wl_hook_code((void *)0x4A3FA0, (void *)d1gp_factory, (void **)&oD1gpFactory, "its factory settings (+0xa3fa0): CONNECTION METHOD from LINK");
    static const unsigned char readWas[6] = {0x81, 0xEC, 0x04, 0x01, 0x00, 0x00};
    if (!memcmp((void *)0x4A4120, readWas, sizeof readWas))
        wl_hook_code((void *)0x4A4120, (void *)d1gp_settings_read, (void **)&oD1gpSettingsRead,
                     "its settings' read (+0xa4120): CONNECTION METHOD from LINK");
    static const unsigned char connectWas[5] = {0x83, 0xEC, 0x4C, 0xA1, 0xD8};
    if (!memcmp((void *)0x484AC0, connectWas, sizeof connectWas))
        wl_hook_code((void *)0x484AC0, (void *)d1gp_connect, (void **)&oD1gpConnect, "its connection to the host (+0x84ac0)");
    static const unsigned char was[2] = {0x75, 0x4A}, never[2] = {0x90, 0x90}, always[1] = {0xEB};
    if (wl_link_cabinet() == 1)
        wl_patch_code((void *)0x484CB9, was, never, sizeof never, "linked: this cabinet hosts (CONNECTION METHOD = HOST)");
    else
    {
        wl_patch_code((void *)0x484CB9, was, always, sizeof always, "linked: this cabinet is the client (CONNECTION METHOD = CLIENT)");
        // Its Connect to the host it found failed in 47 ms (0x80158080) once DirectPlay had opened
        // and closed its port 55555 twice: the client's own port left to
        // DirectPlay (2302 and up, as its search had), its "port" not added (+0x84b6e: to +0x84bae)
        static const unsigned char portWas[5] = {0xA1, 0x00, 0xF6, 0x61, 0x00}, skip[2] = {0xEB, 0x3E};
        wl_patch_code((void *)0x484B6E, portWas, skip, sizeof skip, "linked: the client's own port left to DirectPlay");
    }
}

// Valve Limit R's link: DirectPlay (Windows' dpnet.dll), 4 cabinets, UDP 13400. Its NETWORK-ID
// (the test menu's, d:\expdat, bits 20-22 of its first word less one) chooses: 1 hosts, the others
// connect to 192.168.64.100 (then the odd ones to .102), the addresses it gives the PCs
// (AddIPAddress, refused: system.cpp). Linked, they are LINK's PCs 1 and 3, and its NETWORK-ID its
// place in LINK, set again after each read of its settings (+0xafb0)
#define VLR_SETTINGS ((volatile DWORD *)0x581E40)
static int(__fastcall *oVlrRead)(void *self, void *edx, int backup);
static int __fastcall vlr_read(void *self, void *edx, int backup)
{
    int r = oVlrRead(self, edx, backup);
    if (wl_link_count())
        *VLR_SETTINGS = (*VLR_SETTINGS & ~0x700000u) | (DWORD)((wl_link_cabinet() - 1) & 7) << 20;
    return r;
}

static void vlimitr_settings(void)
{
    if (!wl_link_settings(GetModuleHandleW(NULL)))
        return;
    static const unsigned char readWas[12] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x81, 0xEC, 0x84, 0x0F, 0x00, 0x00};
    if (!memcmp((void *)0x40AFB0, readWas, sizeof readWas))
        wl_hook_code((void *)0x40AFB0, (void *)vlr_read, (void **)&oVlrRead, "its settings' read (launcher.exe+0xafb0): NETWORK-ID from LINK");
    static const char host1[16] = "192.168.64.100", host3[16] = "192.168.64.102";
    char address[16] = "";
    if (wl_link_address(1, address, sizeof address))
        wl_patch_code((void *)0x4CB248, host1, address, sizeof address, "the host's address: LINK's PC 1");
    memset(address, 0, sizeof address);
    if (wl_link_address(3, address, sizeof address))
        wl_patch_code((void *)0x4CB258, host3, address, sizeof address, "the second host's address: LINK's PC 3");
    wl_log("game: Valve Limit R linked: NETWORK-ID %d (%s)", wl_link_cabinet(), wl_link_cabinet() == 1 ? "it hosts the race" : "it joins cabinet 1");
}

static void taito_hide(int index)
{
    g_inputs[index].action = NULL;
}

// One table covers every Taito game. An action the game in front does not read is dropped, so
// Chase H.Q. 2 does not list Battle Gear's shifter and Wacky Races does not list the nitro.
// Battle Gear keeps the Pro cabinet's clutch and H shifter too: the cabinet type is known only
// once its settings are read, and a standard cabinet simply leaves those rows unbound.
static void taito_inputs(int bg4, int d1gp, int vlimitr, int wacky)
{
    int view = 0, hazard = 0, overtake = 0, side = 0, shift = 0;
    int nitro = 0, shiftNitro = 0, clutch = 0, gears = 0, lever = 0, entry = 0, card = 0;
    if (bg4)
    {
        view = hazard = overtake = side = shift = clutch = gears = 1;
        entry = bg4 == BG4_TUNED;
    }
    else if (d1gp)
        view = side = shift = 1;
    else if (vlimitr)
        view = side = shift = nitro = 1;
    else if (wacky)
        view = lever = card = 1;
    else
        shift = nitro = shiftNitro = 1;
    if (!view)
        taito_hide(IN_VIEW);
    if (!hazard)
        taito_hide(IN_HAZARD);
    if (!overtake)
        taito_hide(IN_OVERTAKE);
    if (!side)
        taito_hide(IN_SIDE_BRAKE);
    if (!shift)
    {
        taito_hide(IN_SHIFT_UP);
        taito_hide(IN_SHIFT_DOWN);
    }
    if (!nitro)
        taito_hide(IN_NITRO);
    if (!shiftNitro)
        taito_hide(IN_SHIFT_NITRO);
    if (!clutch)
        taito_hide(IN_CLUTCH);
    if (!gears)
        for (int i = 0; i < 6; i++)
            taito_hide(IN_GEAR1 + i);
    if (!lever)
        taito_hide(IN_LEVER);
    if (!entry)
        taito_hide(IN_ENTRY_KEY);
    if (!card)
        taito_hide(IN_CARD);
}

int wl_game_taito(const wchar_t *exePath, const char **name, const char **title)
{
    const wchar_t *base = wcsrchr(exePath, L'\\');
    base = base ? base + 1 : exePath;
    wchar_t dir[MAX_PATH];
    wcsncpy_s(dir, MAX_PATH, exePath, base - exePath);
    int bg4 = (!_wcsicmp(base, L"game.exe") || !_wcsicmp(base, L"game4.exe")) && exists(dir, L"game.inf") && exists(dir, L"data\\drivedata");
    int chq2 = !_wcsicmp(base, L"game.exe") && exists(dir, L"chq2.ini");
    int d1gp = !bg4 && !_wcsicmp(base, L"game.exe") && exists(dir, L"IFC23.dll") && exists(dir, L"game.inf");
    int vlimitr = !_wcsicmp(base, L"launcher.exe") && exists(dir, L"game.inf") && exists(dir, L"data\\bin2");
    int wacky = !_wcsicmp(base, L"launcher.exe") && exists(dir, L"wr.ini");
    if (!bg4 && !chq2 && !d1gp && !vlimitr && !wacky)
        return 0;
    // Battle Gear 4's two editions, told apart by their exe's time stamp: Tuned (2007, v2.08, its
    // Pro cabinet included) and the first one (2006, OpenParrot's "BG4_Eng"); anything else is
    // left alone
    if (bg4)
    {
        const unsigned char *exe = (const unsigned char *)GetModuleHandleW(NULL);
        DWORD stamp = *(const DWORD *)(exe + *(const DWORD *)(exe + 0x3C) + 8);
        bg4 = stamp == 0x4675EF6F ? BG4_TUNED : stamp == 0x446D0EFA ? BG4_ORIGINAL : 0;
        if (!bg4)
        {
            wl_log("game: Battle Gear 4, edition not known (time stamp %08lx): observing only", stamp);
            return 0;
        }
    }
    *name = bg4 == BG4_TUNED ? "bg4" : bg4 ? "bg4eng" : d1gp ? "d1gp" : vlimitr ? "vlimitr" : wacky ? "wacky" : "chasehq2";
    *title = bg4 == BG4_TUNED ? "Battle Gear 4 Tuned"
             : bg4            ? "Battle Gear 4"
             : d1gp           ? "D1GP Arcade"
             : vlimitr        ? "Valve Limit R"
             : wacky          ? "Wacky Races"
                              : "Chase H.Q. 2";
    wl_log("game: %s (Taito Type X%s)", *title, bg4 ? "+" : vlimitr ? "" : "2");
    if (bg4 == BG4_TUNED)
        wl_game_set_boards("Controls on JVS board, answered as Sega 837-14572, JVS 3.0 (COM2); a second JVS board on the Pro cabinet "
                           "(H shifter, gate motor)",
                           "Motor board: Taito steering board, Battle Gear protocol (COM1, 38400 bauds)");
    else if (bg4)
        wl_game_set_boards("Controls on JVS board, answered as Sega 837-14572, JVS 3.0 (COM2)",
                           "Motor board: Taito steering board, Battle Gear protocol (COM1, 38400 bauds)");
    else if (vlimitr)
        wl_game_set_boards("Controls on JVS board, answered as Sega 837-14572, JVS 3.0 (COM2)",
                           "Motor board: Taito steering board, Battle Gear protocol (COM1, 38400 bauds)");
    else if (d1gp)
        wl_game_set_boards("Controls on JVS board, answered as Sega 837-14572, JVS 3.0 (COM2); wheel and pedals on a DirectInput wheel "
                           "(\"Immersion TouchSense Steering Wheel\")",
                           "Motor board: none, Immersion TouchSense force feedback (DirectInput effects) on the wheel");
    else
        wl_game_set_boards("Controls on JVS board, answered as Sega 837-14572, JVS 3.0 (COM2)",
                           "Motor board: none, the JVS board's outputs drive the motor (torque 0..15, direction)");

    // D:\ and E:\ are the game's folder
    char folder[MAX_PATH];
    WideCharToMultiByte(CP_ACP, 0, dir, -1, folder, sizeof folder, NULL, NULL);
    size_t n = strlen(folder);
    if (n && folder[n - 1] == '\\')
        folder[n - 1] = 0;
    wl_files_redirect("D:", folder);
    wl_files_redirect("E:", folder);
    wl_hooks_add(g_hooks, sizeof g_hooks / sizeof g_hooks[0]);
    taito_inputs(bg4, d1gp, vlimitr, wacky);
    wl_inputs_set_table(g_inputs, IN_COUNT);
    wl_jvs_register(&g_jvs);
    if (wl_patch_iat(GetModuleHandleW(NULL), "user32.dll", "GetForegroundWindow", (void *)hGetForegroundWindow, (void **)&oGetForegroundWindow))
        wl_log("game: its window always the one in front (GetForegroundWindow)");
    if (chq2)
    {
        // The steering calibration at start skipped (OpenParrot's TypeX2Generic.cpp, GPL v3)
        static const unsigned char jne = 0x75, jmp = 0xEB;
        wl_patch_code((void *)0x4107E3, &jne, &jmp, 1, "calibration skipped");
        wl_hooks_add(g_chq2Hooks, sizeof g_chq2Hooks / sizeof g_chq2Hooks[0]);
        static const unsigned char lookupWas[8] = {0x53, 0x8B, 0x5C, 0x24, 0x0C, 0x55, 0x8B, 0x6C};
        static const unsigned char textWas[8] = {0x55, 0x8B, 0x6C, 0x24, 0x08, 0x56, 0x57, 0xBF};
        static const unsigned char networkWas[8] = {0x83, 0xEC, 0x14, 0xA1, 0x60, 0x72, 0x5D, 0x00};
        if (!memcmp((void *)0x401FA0, lookupWas, sizeof lookupWas))
            wl_hook_code((void *)0x401FA0, (void *)chq2_setting, (void **)&oChq2Setting, "chq2.ini's settings (+0x1fa0): LINKHOST from LINK");
        if (!memcmp((void *)0x401F30, textWas, sizeof textWas))
            wl_hook_code((void *)0x401F30, (void *)chq2_text, (void **)&oChq2Text, "chq2.ini's text settings (+0x1f30): HOSTADDR from LINK");
        if (!memcmp((void *)0x465BF0, networkWas, sizeof networkWas))
            wl_hook_code((void *)0x465BF0, (void *)chq2_network, (void **)&oChq2Network, "its network check (+0x65bf0): network ID from LINK");
        chq2_declare_outputs();
        wl_game_use_options("chasehq2");
        wl_game_on_settings(chq2_settings);
        wl_game_option_hooks("FFB_STRENGTH", chq2_strength_apply, NULL);
        wl_game_option_hooks("FFB_AVERAGE", chq2_average_apply, NULL);
        wl_game_option_hooks("FFB_DAMPER", chq2_damper_apply, NULL);
        wl_game_option_hooks("SOUND_VOLUME", chq2_volume_apply, NULL);
        wl_game_option_hooks("SOUND_GAIN", chq2_gain_apply, NULL);
        return 1;
    }
    if (d1gp)
    {
        wl_vdinput_register(&g_d1gpWheel);
        wl_game_use_options("link2");
        wl_game_on_settings(d1gp_settings);
        g_d1gp = 1;
        return 1;
    }
    if (wacky)
    {
        // The cabinets are linked by DirectPlay (Windows' dpnet.dll, UDP 13405, session
        // "wracesnet", 4 at most): network ID 1 (LINKID 0) hosts the race, the others connect to
        // it (HOSTADDR, 192.168.66.110 by default) and host themselves when it does not answer.
        // Alone, it is the host, unless wr.ini says otherwise; linked, its ID is its place in LINK
        // and HOSTADDR LINK's first PC
        static const unsigned char lookupWas[8] = {0x53, 0x8B, 0x5C, 0x24, 0x0C, 0x55, 0x8B, 0x6C};
        static const unsigned char textWas[8] = {0x55, 0x8B, 0x6C, 0x24, 0x08, 0x56, 0x57, 0xBF};
        void *lookup = (void *)0x403390, *text = (void *)0x403320;
        if (!memcmp(lookup, lookupWas, sizeof lookupWas))
            wl_hook_code(lookup, (void *)wacky_setting, (void **)&oWackySetting, "wr.ini's settings (Launcher.exe+0x3390): LINKID 0 by default");
        if (!memcmp(text, textWas, sizeof textWas))
            wl_hook_code(text, (void *)wacky_text, (void **)&oWackyText, "wr.ini's text settings (Launcher.exe+0x3320): HOSTADDR from LINK");
        // The password kept by the Aime card
        static const unsigned char entryWas[8] = {0x83, 0xEC, 0x28, 0x8B, 0x0D, 0x2C, 0x9C, 0x1B};
        static const unsigned char passwordWas[8] = {0x83, 0xEC, 0x08, 0x8D, 0x04, 0x24, 0x68, 0xD0};
        static const unsigned char clearWas[7] = {0x33, 0xC0, 0xA3, 0xD0, 0xA8, 0x1B, 0x08};
        static const unsigned char decodeWas[8] = {0x8B, 0x44, 0x24, 0x04, 0x56, 0x57, 0x68, 0xF0};
        void *entry = (void *)0x479DD0, *password = (void *)0x47DB50, *clear = (void *)0x47DA80;
        if (!memcmp(entry, entryWas, sizeof entryWas) && !memcmp(password, passwordWas, sizeof passwordWas) && !memcmp(clear, clearWas, sizeof clearWas) &&
            !memcmp((void *)wackyDecode, decodeWas, sizeof decodeWas))
        {
            wl_hook_code(entry, (void *)wacky_entry, (void **)&oWackyEntry, "its password's entry (Launcher.exe+0x79dd0): the Aime card's");
            wl_hook_code(password, (void *)wacky_password, (void **)&oWackyPassword, "its password at the end (+0x7db50): saved for the Aime card");
            wl_hook_code(clear, (void *)wacky_clear, (void **)&oWackyClear, "the player's record cleared (+0x7da80): the next player's card");
        }
        else
            wl_log("game: Wacky Races: its password's code not the one known: no Aime card");
        wl_game_use_options("wacky");
        wl_game_on_settings(wacky_settings);
        g_wacky = 1;
        return 1;
    }
    if (vlimitr)
    {
        wl_dinput_hide_controllers();
        InitializeCriticalSection(&g_wheelLock);
        wl_vdev_register(&g_wheel);
        wl_vdev_label("COM1", WL_N("Carte du volant"));
        wl_game_use_options("link4");
        wl_game_on_settings(vlimitr_settings);
        g_vlimitr = 1;
        return 1;
    }

    // No menu bar on the window (its LoadMenu, Tuned +0x1f21b0, the first edition +0x1b8030,
    // returns at once: OpenParrot's "windowed off", TypeX2Generic.cpp, GPL v3)
    int tuned = bg4 == BG4_TUNED;
    static const unsigned char menuWas[3] = {0x0F, 0xB7, 0x44}, ret4[3] = {0xC2, 0x04, 0x00};
    wl_patch_code((void *)(ULONG_PTR)(tuned ? 0x5F21B0 : 0x5B8030), menuWas, ret4, 3, "no menu bar");
    // The intro, black and stuck without it: a field the game leaves unset is set to 1.0 where it
    // stores its neighbour (OpenParrot's IntroFix, TypeX2Generic.cpp, GPL v3). Code put in padding
    // (Tuned +0x57ace, the first edition +0x46e3e), jumped to from the store (+0x57f01, +0x471b5).
    static const unsigned char pad15[15] = {0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC};
    static const unsigned char cave[15] = {0x89, 0x68, 0x14, 0xC7, 0x40, 0x08, 0x00, 0x00, 0x80, 0x3F, 0x83, 0xC1, 0x08, 0xEB, 0x0A};
    static const unsigned char backTuned[5] = {0xE9, 0x1B, 0x04, 0x00, 0x00}, backFirst[5] = {0xE9, 0x5F, 0x03, 0x00, 0x00};
    static const unsigned char storeWas[6] = {0x89, 0x68, 0x14, 0x83, 0xC1, 0x08};
    static const unsigned char toCaveTuned[6] = {0xE9, 0xC8, 0xFB, 0xFF, 0xFF, 0x90}, toCaveFirst[6] = {0xE9, 0x84, 0xFC, 0xFF, 0xFF, 0x90};
    unsigned char *at = (unsigned char *)(ULONG_PTR)(tuned ? 0x457ACE : 0x446E3E);
    if (wl_patch_code(at, pad15, cave, 15, "intro fix") && wl_patch_code(at + 0x19, pad15, tuned ? backTuned : backFirst, 5, "intro fix, back"))
        wl_patch_code((void *)(ULONG_PTR)(tuned ? 0x457F01 : 0x4471B5), storeWas, tuned ? toCaveTuned : toCaveFirst, 6, "intro fix, jump");
    // Tuned's music and effects on the right side 46 dB down: its master volume (+0x256e00, for
    // each of the mixer's first six buffers) goes to DirectSound as a pan, 5420 - 10000 x volume,
    // -4580 at full volume (measured: STEREO's right side 45 dB down, CABINET's mixed down 10 dB
    // down, here and on a cabinet). Given as 0, the middle (mov eax, 5420; sub eax, [ebp+0xc]
    // to xor eax, eax); the volume was never applied
    static const unsigned char panWas[8] = {0xB8, 0x2C, 0x15, 0x00, 0x00, 0x2B, 0x45, 0x0C};
    static const unsigned char panMiddle[8] = {0x31, 0xC0, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
    if (tuned)
        wl_patch_code((void *)(ULONG_PTR)0x656E41, panWas, panMiddle, 8, "its volume given as a pan: the middle");
    wl_hooks_add(g_bg4Hooks, sizeof g_bg4Hooks / sizeof g_bg4Hooks[0]);
    // The game takes the first DirectInput game controller, exclusively (vJoy on the test PC)
    wl_dinput_hide_controllers();
    InitializeCriticalSection(&g_wheelLock);
    wl_vdev_register(&g_wheel);
    wl_vdev_label("COM1", WL_N("Carte du volant"));
    wl_log("emulated steering board on COM1 (Taito)");
    if (tuned)
    {
        wl_game_use_options("bg4");
        wl_game_option_hooks("KEY_ID", bg4_key_id_apply, NULL);
        wl_game_set_write_name_of(bg4_write_name);
        wl_game_on_settings(bg4_settings);
    }
    else
        wl_game_on_settings(bg4_link);
    g_bg4 = bg4;
    return 1;
}
