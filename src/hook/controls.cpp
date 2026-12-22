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

// Written for windowsloader; the controls.ini syntax and the action names are linuxloader's
// (docs/Controls-Guide.md there), so one file serves both loaders.

#include <windows.h>
#include <SDL3/SDL.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "controls.h"
#include "ffb.h"
#include "ffbdirect.h"
#include "game.h"
#include "hooks.h"
#include "inputs.h"
#include "io4in.h"
#include "lang.h"
#include "log.h"
#include "menu.h"
#include "pause.h"
#include "settings.h"
#include "vdinput.h"

// ------------------------------------------------------------------------------
// Bindings
// ------------------------------------------------------------------------------

// The syntax (controlsini.h), shared with the picker
typedef WlSource Source;

#define MAX_COMBO 3
#define MAX_ALTERNATIVES 8

struct Alternative
{
    Source parts[MAX_COMBO]; // all pressed together ("A + B")
    int count;
};

struct Binding
{
    Alternative alt[MAX_ALTERNATIVES];
    int count;
};

struct InputBinds
{
    Binding main; // ACTION
    Binding low;  // ACTION_Left of an axis, ACTION_Digital of a pedal
    Binding high; // ACTION_Right of an axis
    double deadzone;
    double keyValue;           // where its keys and buttons have brought it (key_ramp)
    unsigned long long keyLast; // when, QueryPerformanceCounter's
};

// [Config] Axis_Key_Ramp, Axis_Key_Return (hikaruloader's, as MAME's keys on an analog control): a
// key or a button on an axis or a pedal takes it to its end in Axis_Key_Ramp ms, back to the
// middle (or released) in Axis_Key_Return ms when let go or turned the other way; 0 at once
static volatile LONG g_keyRampMs = 500, g_keyReturnMs = 250;

#define MAX_INPUTS 64
static InputBinds g_binds[MAX_INPUTS];
static wchar_t g_ini[MAX_PATH];

static int g_ownRead; // read_binding took a key of the game's own section

static void read_binding(const char *section, const char *action, Binding *b)
{
    memset(b, 0, sizeof *b);
    if (!action)
        return;
    wchar_t ws[96], wk[96], wv[1024];
    char v[3 * 1024]; // 3 UTF-8 bytes at most per UTF-16 unit
    MultiByteToWideChar(CP_UTF8, 0, action, -1, wk, 96);
    // The game's own section first, [<section>.<game's short name>] ([Driving.swdc]): a key there
    // replaces the section's for that game only (a cabinet's button another game uses for other
    // things); the others from the section
    char own[96];
    snprintf(own, sizeof own, "%s.%s", section, wl_game_name());
    MultiByteToWideChar(CP_UTF8, 0, own, -1, ws, 96);
    GetPrivateProfileStringW(ws, wk, L"\x01", wv, 1024, g_ini);
    if (wv[0] == 1 && !wv[1])
    {
        MultiByteToWideChar(CP_UTF8, 0, section, -1, ws, 96);
        GetPrivateProfileStringW(ws, wk, L"", wv, 1024, g_ini);
    }
    else
    {
        g_ownRead = 1;
        wl_log("controls: [%s] %s: the game's own", own, action);
    }
    wl_u8(wv, v, sizeof v);

    char *ctx = NULL;
    for (char *alt = strtok_s(v, ",", &ctx); alt && b->count < MAX_ALTERNATIVES; alt = strtok_s(NULL, ",", &ctx))
    {
        Alternative *a = &b->alt[b->count];
        a->count = 0;
        char *ctx2 = NULL;
        for (char *part = strtok_s(alt, "+", &ctx2); part && a->count < MAX_COMBO; part = strtok_s(NULL, "+", &ctx2))
        {
            if (wl_ctl_parse_source(part, &a->parts[a->count]))
                a->count++;
            else
                wl_log("controls: [%s] %s: \"%s\" not understood", section, action, part);
        }
        if (a->count)
            b->count++;
    }
}

// ------------------------------------------------------------------------------
// Devices: player n is the device whose GUID is P<n+1>_GUID, then the others in SDL's order
// ------------------------------------------------------------------------------

#define MAX_PLAYERS WL_CTL_MAX_PLAYERS

struct Device
{
    SDL_JoystickID id;
    SDL_Joystick *joy;
    SDL_Gamepad *pad;
};

static Device g_players[MAX_PLAYERS];
static int g_keyboardFocus;
// [Input] KEYBOARD_BACKGROUND (false by default): the keyboard's keys (ExitGame's too) read whatever
// window is in front, as the joysticks always are (a cabinet: a front end's window kept in front)
static volatile LONG g_keyboardBackground = -1;

int wl_controls_keyboard_background(void)
{
    if (g_keyboardBackground < 0)
    {
        InterlockedExchange(&g_keyboardBackground, wl_settings_get_bool("Input", "KEYBOARD_BACKGROUND", 0) ? 1 : 0);
        wl_log("controls: [Input] KEYBOARD_BACKGROUND = %s", g_keyboardBackground ? "true (the keyboard read whatever window is in front)"
                                                                                  : "false (the keyboard read while the game's window is in front)");
    }
    return (int)g_keyboardBackground;
}

void wl_controls_set_keyboard_background(int on)
{
    InterlockedExchange(&g_keyboardBackground, on ? 1 : 0);
    wl_settings_write(wl_settings_file(), "Input", "KEYBOARD_BACKGROUND", on ? "true" : "false");
    wl_log("menu: [Input] KEYBOARD_BACKGROUND = %s", on ? "true" : "false");
}
// Held to change g_players (the controls thread, exclusive) and by the settings menu to read them
static SRWLOCK g_devicesLock = SRWLOCK_INIT;

// ------------------------------------------------------------------------------
// Force feedback: one constant effect, updated when the game's force changes (ffb.h), on one
// device; with it a spring, a damper and a sine, made with it (at 0 until a game gives them; on a
// device holding few effects, the first time a game gives each)
// (wl_ffb_set_effects, wl_ffb_set_conditions), when the device has those effects (a damper: a
// friction for a device without one). [Config] of controls.ini: FFB_Strength (percent, 100), FFB_Invert (0/1), FFB_Device
// (AUTO, or empty: player 1's wheel, else the first device with a constant force, as
// linuxloader's: a button box or pedals as player 1 have none, the wheel after them is taken;
// else a force feedback device's name as the system gives it, compared whole without case or the
// spaces around; --set ForceFeedback.FFB_DEVICE= overrides it, as Supermodel's, Flycast's,
// linuxloader's and sm2-emu's). The chosen device alone plays the effects, whichever device the
// wheel is read from; of two of the same name, player 1's, else the first that has a constant
// force (a Fanatec base is two devices of one name, one without the motor). Not connected: the
// automatic choice, until it is plugged in (devices are reassigned at each plug). A change from
// the settings menu takes effect at once: the old device's effect closed, the current force sent
// to the new one. Windows can take a DirectInput wheel's exclusive access away while the game runs
// (linuxloader's Fanatec ClubSport V2.5 once the game's window drew): acquiring it again stops all
// its effects, so a device that reports their status has them started again (restart_stopped).
// ------------------------------------------------------------------------------

static SDL_Haptic *g_haptic;
static volatile LONG g_ffbStopped; // the game ends: its effects stopped, the wheel not opened again (ffb_stop_now)
static int g_hapticEffect = -1;
enum { SPRING, DAMPER, SINE, EXTRAS };                     // ffb.h's effects beside the constant force
static int g_extra[EXTRAS] = {-1, -1, -1};                 // the wheel's, -1 none
static int g_extraTried[EXTRAS];                           // made or refused once: not asked again
static SDL_HapticEffect g_extraSent[EXTRAS];               // as the wheel has them
static unsigned g_effectsSerial;
static int g_hapticPlayer = -1; // 0: the effects are on player 1's device; -1 another one or none
static int g_hapticStatus;      // the device reports its effects' status (SDL_HAPTIC_STATUS)
static Uint64 g_statusChecked;  // the last check of the effects' status (SDL_GetTicks)
static int g_restarts;          // effects started again, the first ones logged
static int g_restartRun;        // checks in a row that started an effect again
static unsigned g_ffbSerial;
static double g_ffbStrength = 1.0;

// FFB_Strength held to 0 to 200 % (a mistyped value never multiplies the forces past the device's range)
static double ffb_strength(double s)
{
    return s < 0 ? 0 : s > 2 ? 2 : s;
}
static int g_ffbInvert;

#define MAX_FFB_DEVICES 16
static char g_ffbDevice[128];                           // the setting, "" for AUTO
static char g_ffbNames[MAX_FFB_DEVICES][128];           // the connected force feedback devices
static int g_ffbCount;
static char g_ffbPlaying[128];                          // the device the effects go to, "" for none
static volatile LONG g_ffbReopen;                       // the setting changed: reopen in the controls thread
static CRITICAL_SECTION g_ffbLock;                      // the names, read by the settings menu
static INIT_ONCE g_ffbLockOnce = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK init_ffb_lock(PINIT_ONCE, PVOID, PVOID *)
{
    InitializeCriticalSection(&g_ffbLock);
    return TRUE;
}

static void ffb_lock(void)
{
    InitOnceExecuteOnce(&g_ffbLockOnce, init_ffb_lock, NULL, NULL);
    EnterCriticalSection(&g_ffbLock);
}

// A device's name without the spaces around it (in place)
static void trim(char *s)
{
    size_t n = strlen(s), b = 0;
    while (n && isspace((unsigned char)s[n - 1]))
        s[--n] = 0;
    while (isspace((unsigned char)s[b]))
        b++;
    memmove(s, s + b, n - b + 1);
}

static int same_device(const char *a, const char *b)
{
    char x[128], y[128];
    snprintf(x, sizeof x, "%s", a ? a : "");
    snprintf(y, sizeof y, "%s", b ? b : "");
    trim(x);
    trim(y);
    return x[0] && !_stricmp(x, y);
}

static void read_ffb_device(void)
{
    char v[128];
    wl_settings_get("ForceFeedback", "FFB_DEVICE", "", v, sizeof v);
    if (!v[0] && g_ini[0])
    {
        wchar_t w[128];
        GetPrivateProfileStringW(L"Config", L"FFB_Device", L"", w, 128, g_ini);
        wl_u8(w, v, sizeof v); // cut to g_ffbDevice's size
    }
    trim(v);
    ffb_lock();
    snprintf(g_ffbDevice, sizeof g_ffbDevice, "%s", _stricmp(v, "AUTO") ? v : "");
    LeaveCriticalSection(&g_ffbLock);
}

static void close_haptic(void)
{
    wl_ffb_direct_closed();
    if (g_haptic)
        SDL_CloseHaptic(g_haptic);
    g_haptic = NULL;
    g_hapticEffect = -1;
    for (int i = 0; i < EXTRAS; i++)
        g_extra[i] = -1, g_extraTried[i] = 0;
    g_hapticPlayer = -1;
    g_hapticStatus = 0;
    ffb_lock();
    g_ffbPlaying[0] = 0;
    LeaveCriticalSection(&g_ffbLock);
}

// The connected force feedback devices' names, for the settings menu, each once (a Fanatec base
// is two devices of one name: the name picks the one with the motor, so both were the same entry)
static void list_ffb_devices(void)
{
    int count = 0;
    SDL_HapticID *ids = SDL_GetHaptics(&count);
    ffb_lock();
    g_ffbCount = 0;
    for (int i = 0; ids && i < count && g_ffbCount < MAX_FFB_DEVICES; i++)
    {
        const char *name = SDL_GetHapticNameForID(ids[i]);
        int known = 0;
        for (int k = 0; k < g_ffbCount && !known; k++)
            known = same_device(g_ffbNames[k], name ? name : "?");
        if (!known)
            snprintf(g_ffbNames[g_ffbCount++], sizeof g_ffbNames[0], "%s", name ? name : "?");
    }
    LeaveCriticalSection(&g_ffbLock);
    SDL_free(ids);
}

// A device the effects can go to: it has a constant force
static int usable(SDL_Haptic *h)
{
    return h && (SDL_GetHapticFeatures(h) & SDL_HAPTIC_CONSTANT) != 0;
}

// The first connected device with a constant force, opened, other than player 1's (already
// tried); NULL for none
static SDL_Haptic *open_first_usable(SDL_HapticID skip)
{
    int count = 0;
    SDL_HapticID *ids = SDL_GetHaptics(&count);
    SDL_Haptic *h = NULL;
    for (int i = 0; ids && i < count && !h; i++)
    {
        if (ids[i] == skip)
            continue;
        h = SDL_OpenHaptic(ids[i]);
        if (h && !usable(h))
        {
            SDL_CloseHaptic(h);
            h = NULL;
        }
    }
    SDL_free(ids);
    return h;
}

// The chosen device, opened; NULL when none is connected by that name. Player 1's own device
// first when it has the name (the one the wheel is read from), then the first of that name with
// a constant force
static SDL_Haptic *open_chosen(SDL_Haptic **player1)
{
    char chosen[128];
    ffb_lock();
    snprintf(chosen, sizeof chosen, "%s", g_ffbDevice);
    LeaveCriticalSection(&g_ffbLock);
    if (*player1 && usable(*player1) && same_device(SDL_GetHapticName(*player1), chosen))
    {
        SDL_Haptic *h = *player1;
        *player1 = NULL;
        return h;
    }
    int count = 0;
    SDL_HapticID *ids = SDL_GetHaptics(&count);
    SDL_Haptic *h = NULL;
    for (int i = 0; ids && i < count && !h; i++)
        if (same_device(SDL_GetHapticNameForID(ids[i]), chosen) && (h = SDL_OpenHaptic(ids[i])) && !usable(h))
        {
            SDL_CloseHaptic(h);
            h = NULL;
        }
    SDL_free(ids);
    return h;
}

static void constant_effect(SDL_HapticEffect *e, double level)
{
    memset(e, 0, sizeof *e);
    e->type = SDL_HAPTIC_CONSTANT;
    e->constant.direction.type = SDL_HAPTIC_CARTESIAN;
    e->constant.direction.dir[0] = 1; // along the wheel's axis
    e->constant.length = SDL_HAPTIC_INFINITY;
    e->constant.level = (Sint16)(level * 32767);
}

// ffb.h's conditions, along the wheel's axis: a coefficient as hard on both sides (a spring pushing
// away below 0), the most force, and the spring's point: ffb.h's > 0 to the left is the axis's
// negative side (the wheel's position, not the motor's way: FFB_Invert leaves it). The
// coefficient and the most force held within the device's range (FFB_Strength above 100 %)
static void condition_effect(SDL_HapticEffect *e, Uint16 type, double coeff, double saturation, double centre)
{
    coeff = coeff > 1 ? 1 : coeff < -1 ? -1 : coeff;
    saturation = saturation > 1 ? 1 : saturation < 0 ? 0 : saturation;
    memset(e, 0, sizeof *e);
    e->type = type;
    e->condition.direction.type = SDL_HAPTIC_CARTESIAN;
    e->condition.direction.dir[0] = 1;
    e->condition.length = SDL_HAPTIC_INFINITY;
    e->condition.right_sat[0] = e->condition.left_sat[0] = (Uint16)(saturation * 65535);
    e->condition.right_coeff[0] = e->condition.left_coeff[0] = (Sint16)(coeff * 32767);
    e->condition.center[0] = (Sint16)(-centre * 32767);
}

// ffb.h's vibration: a sine along the wheel's axis
static void sine_effect(SDL_HapticEffect *e, double strength, int periodMs)
{
    strength = strength > 1 ? 1 : strength < 0 ? 0 : strength;
    memset(e, 0, sizeof *e);
    e->type = SDL_HAPTIC_SINE;
    e->periodic.direction.type = SDL_HAPTIC_CARTESIAN;
    e->periodic.direction.dir[0] = 1;
    e->periodic.length = SDL_HAPTIC_INFINITY;
    e->periodic.period = (Uint16)(periodMs > 0 ? periodMs : 100);
    e->periodic.magnitude = (Sint16)(strength * 32767);
}

// One of the effects beside the constant force, made and started when the device has it
static int extra_effect(SDL_HapticEffect *e, unsigned feature, const char *name)
{
    if (!(SDL_GetHapticFeatures(g_haptic) & feature))
    {
        wl_log("controls: force feedback: %s has no %s effect", SDL_GetHapticName(g_haptic), name);
        return -1;
    }
    int id = SDL_CreateHapticEffect(g_haptic, e);
    if (id < 0 || !SDL_RunHapticEffect(g_haptic, id, 1))
    {
        wl_log("controls: force feedback: %s effect refused (%s)", name, SDL_GetError());
        return -1;
    }
    return id;
}

// ffb.h's spring, damper and vibration, scaled by FFB_Strength (0 to 200 %, as the constant
// force; each held within the device's range). A damper, or a friction where the device has none
// (both against the wheel's movement)
static void effects_of(const WlFfbEffects *fx, SDL_HapticEffect e[EXTRAS])
{
    double k = g_ffbStrength;
    condition_effect(&e[SPRING], SDL_HAPTIC_SPRING, fx->spring * k, fx->springSaturation * k, fx->springCentre);
    Uint16 damperType = (SDL_GetHapticFeatures(g_haptic) & SDL_HAPTIC_DAMPER) ? SDL_HAPTIC_DAMPER : SDL_HAPTIC_FRICTION;
    condition_effect(&e[DAMPER], damperType, fx->damper * k, k, 0); // its coefficient alone limits it
    sine_effect(&e[SINE], fx->vibration * k, fx->periodMs);
}

static void make_extra(int i, SDL_HapticEffect *e)
{
    static const char *const names[EXTRAS] = {"spring", "damper", "sine"};
    g_extraTried[i] = 1;
    g_extra[i] = extra_effect(e, e->type, i == DAMPER && e->type == SDL_HAPTIC_FRICTION ? "friction (in place of a damper)" : names[i]);
    g_extraSent[i] = *e;
}

// The spring, the damper and the sine made with the constant force when the wheel opens, at the
// game's current values (0 before its first ones), rather than at the game's first use of each:
// one made in a race, while the others are updated many times a second, can be refused (seen on
// vJoy), and Windows' pid.dll then fails cleaning it up (an access violation in this thread, the
// controls lost until the game ends). A device holding few effects gets each at the game's first
// use instead, its room kept for the ones the game uses (FFB_DIRECT's among them)
static void make_effects(void)
{
    WlFfbEffects fx;
    wl_ffb_get_effects(&fx, &g_effectsSerial);
    g_effectsSerial--; // the current effects sent at the next update
    if (SDL_GetMaxHapticEffects(g_haptic) < 8)
        return;
    SDL_HapticEffect e[EXTRAS];
    effects_of(&fx, e);
    char made[64] = "";
    for (int i = 0; i < EXTRAS; i++)
    {
        make_extra(i, &e[i]);
        if (g_extra[i] >= 0)
            snprintf(made + strlen(made), sizeof made - strlen(made), " %s", i == SPRING ? "spring" : i == DAMPER ? "damper" : "sine");
    }
    wl_log("controls: force feedback: made with the constant force:%s", made[0] ? made : " none");
}

static void open_haptic(void)
{
    close_haptic();
    if (g_ffbStopped)
        return;
    list_ffb_devices();
    SDL_Joystick *joy = g_players[0].joy;
    SDL_Haptic *player1 = joy && SDL_IsJoystickHaptic(joy) ? SDL_OpenHapticFromJoystick(joy) : NULL, *own = player1;
    SDL_HapticID ownId = own ? SDL_GetHapticID(own) : 0; // own may be closed below
    char chosen[128];
    ffb_lock();
    snprintf(chosen, sizeof chosen, "%s", g_ffbDevice);
    LeaveCriticalSection(&g_ffbLock);
    if (chosen[0])
    {
        g_haptic = open_chosen(&player1);
        static char told[128]; // said once for each name
        if (!g_haptic && strcmp(told, chosen))
            wl_log("controls: force feedback: \"%s\" (FFB_Device) not connected: the automatic choice until it is", chosen);
        snprintf(told, sizeof told, "%s", g_haptic ? "" : chosen);
    }
    // The automatic choice: player 1's device when it has a constant force, else the first
    // connected one that has (a button box or pedals as player 1: the wheel after them)
    const int automatic = !g_haptic;
    const int p1NoConstant = player1 && !usable(player1);
    if (!g_haptic && usable(player1))
        g_haptic = player1;
    else if (player1)
        SDL_CloseHaptic(player1);
    g_hapticPlayer = g_haptic && g_haptic == own ? 0 : -1; // (own: still open when it is g_haptic)
    if (!g_haptic)
    {
        g_haptic = open_first_usable(ownId);
        // player 1's wheel by another device of its name (a Fanatec base's one with the motor)
        if (g_haptic && joy && same_device(SDL_GetHapticName(g_haptic), SDL_GetJoystickName(joy)))
            g_hapticPlayer = 0;
    }
    if (!g_haptic)
    {
        if (p1NoConstant)
            wl_log("controls: force feedback: player 1's device has no constant force, no other device has one");
        else if (joy && SDL_IsJoystickHaptic(joy))
            wl_log("controls: force feedback: cannot open player 1's device (%s), no other with a constant force", SDL_GetError());
        return;
    }
    if (!(SDL_GetHapticFeatures(g_haptic) & SDL_HAPTIC_CONSTANT))
    {
        wl_log("controls: force feedback: %s has no constant force", SDL_GetHapticName(g_haptic));
        close_haptic();
        return;
    }
    SDL_HapticEffect e;
    constant_effect(&e, 0);
    g_hapticEffect = SDL_CreateHapticEffect(g_haptic, &e);
    if (g_hapticEffect < 0 || !SDL_RunHapticEffect(g_haptic, g_hapticEffect, 1))
    {
        wl_log("controls: force feedback: constant effect refused (%s)", SDL_GetError());
        close_haptic();
        return;
    }
    wl_ffb_get(&g_ffbSerial);
    g_ffbSerial--; // the current force is sent at the next update
    make_effects();
    const char *name = SDL_GetHapticName(g_haptic);
    ffb_lock();
    snprintf(g_ffbPlaying, sizeof g_ffbPlaying, "%s", name ? name : "?");
    LeaveCriticalSection(&g_ffbLock);
    g_hapticStatus = (SDL_GetHapticFeatures(g_haptic) & SDL_HAPTIC_STATUS) != 0;
    g_statusChecked = SDL_GetTicks();
    g_restartRun = 0;
    wl_log("controls: force feedback on %s (%s), strength %d%%%s", g_ffbPlaying,
           !automatic ? "FFB_Device" : g_hapticPlayer == 0 ? "player 1" : "automatic: the first with a constant force",
           (int)(g_ffbStrength * 100), g_ffbInvert ? ", inverted" : "");
}

// The effects the game changed sent again, each only when its own values changed (an update is a
// download to the device)
static void update_effects(void)
{
    WlFfbEffects fx;
    unsigned serial;
    wl_ffb_get_effects(&fx, &serial);
    if (serial == g_effectsSerial)
        return;
    g_effectsSerial = serial;
    SDL_HapticEffect e[EXTRAS];
    effects_of(&fx, e);
    const int used[EXTRAS] = {fx.spring != 0, fx.damper > 0, fx.vibration > 0};
    for (int i = 0; i < EXTRAS; i++)
    {
        if (g_extra[i] >= 0)
        {
            if (memcmp(&e[i], &g_extraSent[i], sizeof e[i]))
            {
                SDL_UpdateHapticEffect(g_haptic, g_extra[i], &e[i]);
                g_extraSent[i] = e[i];
            }
        }
        else if (used[i] && !g_extraTried[i])
            make_extra(i, &e[i]);
    }
}

// The effects the device stopped by itself started again (with their parameters, which it keeps):
// Windows can take a DirectInput wheel's exclusive access away while the game runs; SDL acquires
// it again at the next update and reports success, but acquiring stops every effect of the
// device (linuxloader's Fanatec ClubSport V2.5: no force at all, nothing in the log). Asked every
// quarter second, of a device that reports its effects' status
static void restart_stopped(void)
{
    Uint64 now = SDL_GetTicks();
    if (!g_hapticStatus || now - g_statusChecked < 250)
        return;
    g_statusChecked = now;
    const int ids[] = {g_hapticEffect, g_extra[SPRING], g_extra[DAMPER], g_extra[SINE]};
    int restarted = 0;
    for (int i = 0; i < (int)(sizeof ids / sizeof ids[0]); i++)
    {
        if (ids[i] < 0)
            continue;
        SDL_ClearError();
        bool playing = SDL_GetHapticEffectStatus(g_haptic, ids[i]);
        if (playing || SDL_GetError()[0]) // the status unknown (an error): left alone
            continue;
        if (SDL_RunHapticEffect(g_haptic, ids[i], 1))
        {
            restarted = 1;
            if (g_restarts++ < 20)
                wl_log("controls: force feedback: effect %d had stopped on the device: started again", ids[i]);
        }
    }
    // A device that reports its effects stopped at each check (its status not to be trusted, a
    // force of 0 told as stopped): no more restarts, 8 checks in a row (2 seconds)
    g_restartRun = restarted ? g_restartRun + 1 : 0;
    if (g_restartRun >= 8)
    {
        g_hapticStatus = 0;
        wl_log("controls: force feedback: %s reports its effects stopped at each check: no more restarts", SDL_GetHapticName(g_haptic));
    }
}

static void update_haptic(void)
{
    if (!g_haptic)
        return;
    restart_stopped();
    update_effects();
    // The game's own effects played by the wheel: windowsloader's force, made of the same ones, is left
    // out of it (the outputs and the agent still have it)
    static int wasDirect;
    int direct = wl_ffb_direct_update(g_haptic, g_ffbStrength, g_ffbInvert), changed = direct != wasDirect;
    wasDirect = direct;
    unsigned serial;
    double f = wl_ffb_get(&serial);
    if (!changed && (direct || serial == g_ffbSerial))
        return;
    g_ffbSerial = serial;
    if (direct)
        f = 0;
    // > 0 pushes left, as SDL's: its direction is where the force comes from, the cartesian (1, 0) the
    // right (90 degrees in DirectInput, as vJoy reports it), so a positive level pushes to the left
    // (linuxloader's forceFeedback.c the same)
    double level = f * g_ffbStrength * (g_ffbInvert ? -1 : 1);
    if (level > 1)
        level = 1;
    if (level < -1)
        level = -1;
    SDL_HapticEffect e;
    constant_effect(&e, level);
    SDL_UpdateHapticEffect(g_haptic, g_hapticEffect, &e);
}

static char g_playerNames[MAX_PLAYERS][64]; // for the settings menu

static void close_devices(void)
{
    close_haptic();
    memset(g_playerNames, 0, sizeof g_playerNames);
    for (int i = 0; i < MAX_PLAYERS; i++)
    {
        if (g_players[i].pad)
            SDL_CloseGamepad(g_players[i].pad);
        else if (g_players[i].joy)
            SDL_CloseJoystick(g_players[i].joy);
        memset(&g_players[i], 0, sizeof g_players[i]);
    }
}

static void open_devices(void);

static const char *volatile g_stage = "starting SDL"; // what the controls thread does, for the watch

static void assign_devices(void)
{
    AcquireSRWLockExclusive(&g_devicesLock);
    open_devices();
    ReleaseSRWLockExclusive(&g_devicesLock);
}

// The controllers connected at the last opening: SDL_Init announces them again
// (SDL_EVENT_JOYSTICK_ADDED), which must not open them all a second time (a device closed and
// opened again at once: vJoy's driver may never answer, the controls thread stuck)
#define MAX_KNOWN 64
static SDL_JoystickID g_known[MAX_KNOWN];
static int g_knownCount;

static int known_device(SDL_JoystickID id)
{
    for (int i = 0; i < g_knownCount; i++)
        if (g_known[i] == id)
            return 1;
    return 0;
}

static void open_devices(void)
{
    close_devices();
    int count = 0;
    SDL_JoystickID *ids = SDL_GetJoysticks(&count);
    g_knownCount = 0;
    for (int i = 0; ids && i < count && g_knownCount < MAX_KNOWN; i++)
        g_known[g_knownCount++] = ids[i];
    if (!ids)
        return;
    char guid[64];
    // The same numbering as the picker's (controlsini.cpp)
    SDL_JoystickID players[MAX_PLAYERS];
    wl_ctl_assign_players(ids, count, g_ini, players);
    for (int p = 0; p < MAX_PLAYERS; p++)
        g_players[p].id = players[p];
    SDL_free(ids);

    for (int p = 0; p < MAX_PLAYERS; p++)
    {
        Device *d = &g_players[p];
        if (!d->id)
            continue;
        if (SDL_IsGamepad(d->id))
        {
            d->pad = SDL_OpenGamepad(d->id);
            d->joy = d->pad ? SDL_GetGamepadJoystick(d->pad) : NULL;
        }
        if (!d->joy)
            d->joy = SDL_OpenJoystick(d->id);
        char error[256] = "";
        if (!d->joy)
            snprintf(error, sizeof error, "%s", SDL_GetError());
        SDL_GUIDToString(SDL_GetJoystickGUIDForID(d->id), guid, sizeof guid);
        if (d->joy)
            wl_log("controls: player %d = %s (%s, GUID %s)", p + 1, SDL_GetJoystickNameForID(d->id), d->pad ? "gamepad" : "joystick", guid);
        else
            wl_log("controls: player %d NOT OPENED: %s (GUID %s): %s. The game has no wheel, pedal nor button from it", p + 1,
                   SDL_GetJoystickNameForID(d->id), guid, error);
        // The menu says it too
        snprintf(g_playerNames[p], sizeof g_playerNames[p], d->joy ? "%s" : wl_tr("%s (ouverture refusée)"), SDL_GetJoystickNameForID(d->id));
    }
    g_stage = "opening the force feedback device";
    open_haptic();
}

// ------------------------------------------------------------------------------
// Reading
// ------------------------------------------------------------------------------

static double axis_value(const Source *s)
{
    Device *d = &g_players[s->player < MAX_PLAYERS ? s->player : 0];
    return wl_ctl_source_axis(s, d->joy, d->pad);
}

static int pressed(const Source *s)
{
    Device *d = &g_players[s->player < MAX_PLAYERS ? s->player : 0];
    return wl_ctl_source_pressed(s, d->joy, d->pad, g_keyboardFocus);
}

static int binding_pressed(const Binding *b)
{
    for (int i = 0; i < b->count; i++)
    {
        int all = 1;
        for (int j = 0; j < b->alt[i].count && all; j++)
            all = pressed(&b->alt[i].parts[j]);
        if (all)
            return 1;
    }
    return 0;
}

// A pedal 0..1 from one source: a trigger's own range, a joystick axis from end to end, half an axis
static double pedal_of(const Source *s)
{
    if (s->kind != SRC_JOY_AXIS && s->kind != SRC_GC_AXIS)
        return pressed(s) ? 1 : 0;
    double a = axis_value(s);
    switch (s->part)
    {
    case PART_POSITIVE_HALF:
        return a > 0 ? a : 0;
    case PART_NEGATIVE_HALF:
        return a < 0 ? -a : 0;
    case PART_POSITIVE:
    case PART_NEGATIVE:
        return pressed(s) ? 1 : 0;
    default:
        if (s->kind == SRC_GC_AXIS && (s->index == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || s->index == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER))
            return a > 0 ? a : 0;
        return (a + 1) / 2;
    }
}

static double apply_deadzone(double v, double dz)
{
    double m = fabs(v);
    if (m <= dz)
        return 0;
    return (v > 0 ? 1 : -1) * (m - dz) / (1 - dz);
}

// Where the keys and buttons of an axis or a pedal bring it now, toward target (-1, 0 or 1): to the
// end in Axis_Key_Ramp, back to 0 in Axis_Key_Return when let go or turned the other way
static double key_ramp(InputBinds *b, double target)
{
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    double dt = b->keyLast ? (double)(now.QuadPart - (LONGLONG)b->keyLast) / (double)freq.QuadPart : 0;
    if (dt > 0.05) // a pause of the thread (the menu, a load): no jump
        dt = 0.05;
    b->keyLast = (unsigned long long)now.QuadPart;
    double ramp = g_keyRampMs / 1000.0, back = g_keyReturnMs / 1000.0;
    double from = b->keyValue, to, step;
    if (target == 0 || (from != 0 && (from > 0) != (target > 0)))
        to = 0, step = back > 0 ? dt / back : 2;
    else
        to = target, step = ramp > 0 ? dt / ramp : 2;
    b->keyValue = from < to ? (from + step < to ? from + step : to) : (from - step > to ? from - step : to);
    return b->keyValue;
}

// A key, a button or half an axis as a button: ramped (key_ramp), not read as an analog value
static int is_button_like(const Source *s)
{
    return (s->kind != SRC_JOY_AXIS && s->kind != SRC_GC_AXIS) || s->part == PART_POSITIVE || s->part == PART_NEGATIVE;
}

// The input's value in the agent's units (axis -1..1 with +1 left, pedal 0..1, switch 0/1)
static double input_value(const WlInput *in, InputBinds *b)
{
    if (in->type == WL_INPUT_SWITCH)
        return binding_pressed(&b->main);

    if (in->type == WL_INPUT_ANALOG)
    {
        int down = binding_pressed(&b->low);
        double v = 0;
        for (int i = 0; i < b->main.count; i++)
        {
            const Source *s = &b->main.alt[i].parts[0];
            if (is_button_like(s))
            {
                down |= pressed(s);
                continue;
            }
            double p = apply_deadzone(pedal_of(s), b->deadzone);
            if (p > v)
                v = p;
        }
        double k = key_ramp(b, down ? 1 : 0);
        return k > v ? k : v;
    }

    // Axis: the source turned furthest wins; SDL's left is negative, the agent's units' positive
    double v = 0;
    int left = binding_pressed(&b->low), right = binding_pressed(&b->high);
    for (int i = 0; i < b->main.count; i++)
    {
        const Source *s = &b->main.alt[i].parts[0];
        if (!((s->kind == SRC_JOY_AXIS || s->kind == SRC_GC_AXIS) && s->part == PART_FULL))
        {
            if (pressed(s))
                left = 1; // a key bound to the axis itself names no side: left
            continue;
        }
        double a = -apply_deadzone(axis_value(s), b->deadzone);
        if (fabs(a) > fabs(v))
            v = a;
    }
    double k = key_ramp(b, (left ? 1 : 0) - (right ? 1 : 0));
    return fabs(k) > fabs(v) ? k : v;
}

static int focus_is_ours(void)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

// ------------------------------------------------------------------------------
// controls.ini
// ------------------------------------------------------------------------------

static const char *section_of(const WlInput *in)
{
    // linuxloader's [Common] holds the actions every game has
    static const char *common[] = {"Test", "P1_Coin", "P2_Coin", "P1_Start", "P2_Start", "P1_Service", "P2_Service"};
    for (int i = 0; i < (int)(sizeof common / sizeof common[0]); i++)
        if (!_stricmp(in->action, common[i]))
            return "Common";
    return "Driving";
}


// A missing controls.ini is written with the defaults; an existing one gets the default lines it
// lacks (a new action, a new setting) and their comments, the user's own lines left as they are
static void write_defaults(void)
{
    wl_ini_merge(g_ini, g_wlControlsDefaults);
}

// [Common] ExitGame, linuxloader's: the game ends (Escape, as under TeknoParrot)
static Binding g_exitGame;

static void load_bindings(void)
{
    char s[96];
    read_binding("Common", "ExitGame", &g_exitGame);
    wl_log("controls: ExitGame = [Common] ExitGame (%d bindings)", g_exitGame.count);
    wl_controls_keyboard_background(); // read and told once
    int ramp = GetPrivateProfileIntW(L"Config", L"Axis_Key_Ramp", 500, g_ini), back = GetPrivateProfileIntW(L"Config", L"Axis_Key_Return", 250, g_ini);
    InterlockedExchange(&g_keyRampMs, ramp < 0 ? 0 : ramp > 10000 ? 10000 : ramp);
    InterlockedExchange(&g_keyReturnMs, back < 0 ? 0 : back > 10000 ? 10000 : back);
    wl_log("controls: keys on an axis or a pedal: %ld ms to the end, %ld ms back (Axis_Key_Ramp, Axis_Key_Return)", g_keyRampMs, g_keyReturnMs);
    for (int i = 0; i < wl_inputs_count() && i < MAX_INPUTS; i++)
    {
        WlInput *in = wl_input_at(i);
        InputBinds *b = &g_binds[i];
        memset(b, 0, sizeof *b);
        if (!in->action)
            continue;
        const char *section = section_of(in);
        g_ownRead = 0;
        read_binding(section, in->action, &b->main);
        if (in->type == WL_INPUT_AXIS)
        {
            snprintf(s, sizeof s, "%s_Left", in->action);
            read_binding(section, s, &b->low);
            snprintf(s, sizeof s, "%s_Right", in->action);
            read_binding(section, s, &b->high);
        }
        else if (in->type == WL_INPUT_ANALOG)
        {
            snprintf(s, sizeof s, "%s_Digital", in->action);
            read_binding(section, s, &b->low);
        }

        // Steer_DeadZone for P1_Steer, as linuxloader's [Config]
        const char *bare = !_strnicmp(in->action, "P1_", 3) ? in->action + 3 : in->action;
        wchar_t key[96];
        swprintf(key, 96, L"%hs_DeadZone", bare);
        b->deadzone = GetPrivateProfileIntW(L"Config", key, in->type == WL_INPUT_SWITCH ? 0 : 500, g_ini) / 32767.0;
        if (g_ownRead)
            wl_log("controls: %s = [%s.%s] %s (%d bindings, the game's own section)", in->name, section, wl_game_name(), in->action,
                   b->main.count + b->low.count + b->high.count);
        else
            wl_log("controls: %s = [%s] %s (%d bindings)", in->name, section, in->action, b->main.count + b->low.count + b->high.count);
    }
}

// ------------------------------------------------------------------------------
// Thread
// ------------------------------------------------------------------------------

static volatile LONG g_running;
static volatile LONG g_reload; // controls.ini changed by the settings menu: reload the bindings
static void capture_step(void);

// The game ending (wl_controls_ffb_stop): the wheel's effects are infinite (SDL_HAPTIC_INFINITY),
// they would be left to the device's driver as the process goes. Stopped by the controls thread,
// the one that talks to SDL; asked by another thread, which then waits for it a little
static DWORD g_controlsThread;
static volatile LONG g_ffbStopAsked;
static HANDLE g_ffbStopDone;

static void ffb_stop_now(void)
{
    if (InterlockedExchange(&g_ffbStopped, 1))
        return;
    if (g_haptic)
    {
        SDL_StopHapticEffects(g_haptic);
        wl_log("controls: force feedback: the effects stopped on %s (the game ends)", SDL_GetHapticName(g_haptic));
    }
    else
        wl_log("controls: force feedback: no wheel open, nothing to stop (the game ends)");
    close_haptic();
}

void wl_controls_ffb_stop(void)
{
    if (!g_running || g_ffbStopped)
        return;
    if (GetCurrentThreadId() == g_controlsThread)
    {
        ffb_stop_now();
        return;
    }
    InterlockedExchange(&g_ffbStopAsked, 1);
    if (g_ffbStopDone)
        WaitForSingleObject(g_ffbStopDone, 300);
}

static volatile LONG g_keyPresses[256]; // WM_KEYDOWN seen by the game's window since the last poll

void wl_controls_key_pressed(int vk)
{
    if (vk > 0 && vk < 256)
        InterlockedExchange(&g_keyPresses[vk], 1);
}

// ExitGame's keys count while the game's window is in front, or before it has ever been: a front
// end started from afar (a scheduled task, another session's program) keeps its own window in front
// and Windows refuses the game's, whose Escape would otherwise end nothing. Once the game's window
// has had the focus, another program's in front keeps them (not in agent mode: no window of its own)
static int g_hadFocus;

static int exit_keys_count(void)
{
    static int agent = -1;
    if (agent < 0)
    {
        wchar_t v[8];
        agent = GetEnvironmentVariableW(L"WINDOWSLOADER_AGENT", v, 8) && v[0] == L'1';
    }
    return g_keyboardFocus || (!g_hadFocus && !agent);
}

// A key counts when it is held, or was pressed in the game's window since the last poll
// (wl_controls_key_pressed)
// The presses of all ExitGame's keys taken at each poll, before any test: one left there would complete
// a combination (Alt + F4) much later, when its other key is pressed alone
static void exit_presses(unsigned char seen[256])
{
    memset(seen, 0, 256);
    for (int i = 0; i < g_exitGame.count; i++)
        for (int j = 0; j < g_exitGame.alt[i].count; j++)
        {
            const Source *s = &g_exitGame.alt[i].parts[j];
            if (s->kind == SRC_KEY && s->index > 0 && s->index < 256 && InterlockedExchange(&g_keyPresses[s->index], 0))
                seen[s->index] = 1;
        }
}

static int exit_pressed(void)
{
    unsigned char seen[256];
    exit_presses(seen);
    for (int i = 0; i < g_exitGame.count; i++)
    {
        int all = 1;
        for (int j = 0; j < g_exitGame.alt[i].count && all; j++)
        {
            const Source *s = &g_exitGame.alt[i].parts[j];
            if (s->kind != SRC_KEY)
            {
                all = pressed(s);
                continue;
            }
            int counted = s->index > 0 && s->index < 256 && seen[s->index];
            all = exit_keys_count() && (counted || (GetAsyncKeyState(s->index) & 0x8000));
        }
        if (all)
            return 1;
    }
    return 0;
}

// ExitGame's keys held while another program's window is in front (the game's not taking them):
// told once a press, with the program in front, so that the log explains an Escape without effect
static void exit_keys_elsewhere(void)
{
    static int was, told;
    int down = 0;
    for (int i = 0; i < g_exitGame.count && !down; i++)
        for (int j = 0; j < g_exitGame.alt[i].count && !down; j++)
        {
            const Source *s = &g_exitGame.alt[i].parts[j];
            down = s->kind == SRC_KEY && s->index > 0 && s->index < 256 && (GetAsyncKeyState(s->index) & 0x8000);
        }
    if (down && !was && !exit_keys_count() && told < 20)
    {
        told++;
        char name[MAX_PATH] = "?";
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        DWORD size = MAX_PATH;
        if (p)
        {
            QueryFullProcessImageNameA(p, 0, name, &size);
            CloseHandle(p);
        }
        wl_log("controls: ExitGame's key pressed, but another program's window is in front (%s): not taken", name);
    }
    was = down;
}

// ExitGame pressed: the game ends at once, as with the menu's "Quitter le jeu" (the launcher then
// closes the programs it started with it). Not while the settings menu is open (Escape is its own
// there), nor for a press already held before: only a new one counts
static void exit_step(void)
{
    static int was = 1;
    exit_keys_elsewhere();
    int down = exit_pressed();
    if (down && !was && !wl_menu_is_open())
    {
        wl_log(g_keyboardFocus ? "controls: ExitGame: the game ends"
                               : "controls: ExitGame: the game ends (its window never had the focus: another program's in front)");
        TerminateProcess(GetCurrentProcess(), 0);
    }
    was = down;
}

// XInput DLLs left in the game's folder by another tool (x360kb, x360ce: keyboard or pad
// emulators): SDL loads XInput by its name alone, which finds them first (F&F Drift: two
// "Xbox 360 Wireless Controller" before the wheel, a brake stuck). Windows' own loaded first by
// their full path, so that the name gives them, to SDL and to the game
static void system_xinput(void)
{
    static const wchar_t *names[] = {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"};
    wchar_t exe[MAX_PATH], sys[MAX_PATH], path[MAX_PATH];
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH) || !GetSystemDirectoryW(sys, MAX_PATH))
        return;
    wchar_t *slash = wcsrchr(exe, L'\\');
    if (!slash)
        return;
    slash[1] = 0;
    for (int i = 0; i < 3; i++)
    {
        swprintf(path, MAX_PATH, L"%s%s", exe, names[i]);
        if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
            continue;
        swprintf(path, MAX_PATH, L"%s\\%s", sys, names[i]);
        HMODULE m = LoadLibraryW(path);
        wl_log("controls: %S in the game's folder (another tool's): Windows' own %s", names[i], m ? "used" : "missing, the folder's used");
    }
}

static volatile LONG g_aliveTick;                         // GetTickCount at the controls loop's last turn
static void controls_alive(void);

static DWORD WINAPI controls_thread(LPVOID)
{
    g_controlsThread = GetCurrentThreadId();
    InterlockedExchange(&g_running, 1);
    wl_busy_enter(); // SDL's own file and device calls go through the hooks untouched

    system_xinput();
    wl_dinput_wait_fix();
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_Init(SDL_INIT_JOYSTICK | SDL_INIT_GAMEPAD | SDL_INIT_HAPTIC))
    {
        wl_log("controls: SDL_Init failed (%s), keyboard only", SDL_GetError());
    }
    else
        wl_io4_start(); // a real IO4 board, one more controller once found
    g_stage = "opening the controllers";
    assign_devices();

    for (;;)
    {
        int changed = 0;
        SDL_Event e;
        while (SDL_PollEvent(&e))
            if ((e.type == SDL_EVENT_JOYSTICK_ADDED && !known_device(e.jdevice.which)) ||
                (e.type == SDL_EVENT_JOYSTICK_REMOVED && known_device(e.jdevice.which)))
                changed = 1;
        if (changed)
        {
            g_stage = "opening the controllers";
            assign_devices();
        }
        else if (InterlockedExchange(&g_ffbReopen, 0)) // FFB_Device changed in the settings menu
        {
            g_stage = "opening the force feedback device";
            open_haptic();
        }
        g_stage = "reading the controls";
        g_keyboardFocus = focus_is_ours();
        if (g_keyboardFocus)
            g_hadFocus = 1;
        else if (wl_controls_keyboard_background())
            g_keyboardFocus = 1;
        if (InterlockedExchange(&g_reload, 0))
            load_bindings();
        capture_step();
        exit_step();

        for (int i = 0; i < wl_inputs_count() && i < MAX_INPUTS; i++)
        {
            WlInput *in = wl_input_at(i);
            if (!in->action || in->held)
                continue;
            // held is checked again under the agent's lock: a hold made meanwhile wins
            wl_input_set_unheld(in, wl_input_raw_of(in, input_value(in, &g_binds[i])));
        }
        g_stage = "sending the force feedback";
        if (InterlockedExchange(&g_ffbStopAsked, 0))
        {
            ffb_stop_now();
            SetEvent(g_ffbStopDone);
        }
        wl_vdinput_tick(wl_paused());
        update_haptic();
        controls_alive();
        Sleep(2);
    }
}

// The controls thread's watch: a device's driver that never answers (vJoy's at its opening) holds
// the controls thread, and no key is read, ExitGame's neither. Told in the log, and ExitGame's keys
// read here meanwhile (the keyboard's alone: SDL belongs to the stuck thread)
#define STUCK_MS 3000

static void controls_alive(void)
{
    InterlockedExchange(&g_aliveTick, (LONG)GetTickCount());
}

static int exit_keys_pressed(void)
{
    if (!focus_is_ours())
        return 0;
    unsigned char seen[256];
    exit_presses(seen);
    for (int i = 0; i < g_exitGame.count; i++)
    {
        int all = g_exitGame.alt[i].count > 0;
        for (int j = 0; j < g_exitGame.alt[i].count && all; j++)
        {
            const Source *s = &g_exitGame.alt[i].parts[j];
            if (s->kind != SRC_KEY || s->index <= 0 || s->index >= 256)
                all = 0;
            else
                all = seen[s->index] || (GetAsyncKeyState(s->index) & 0x8000);
        }
        if (all)
            return 1;
    }
    return 0;
}

static DWORD WINAPI controls_watch(LPVOID)
{
    int stuck = 0, was = 1;
    DWORD stuckSince = 0, lastWatch = GetTickCount();
    for (;;)
    {
        Sleep(100);
        DWORD alive = (DWORD)g_aliveTick; // read first: later than now, the difference would wrap
        DWORD now = GetTickCount(), since = now - alive;
        // This watch woke late itself: the whole process stood still (a game loading, its threads
        // held), the controls thread with it, not alone: not told, its time counted from now
        if (now - lastWatch > 1000 && !stuck)
        {
            lastWatch = now;
            InterlockedExchange(&g_aliveTick, (LONG)now);
            continue;
        }
        lastWatch = now;
        if (since < STUCK_MS)
        {
            if (stuck)
                wl_log("controls: the controls thread runs again, after %lu s", (now - stuckSince) / 1000);
            stuck = 0;
            was = 1;
            continue;
        }
        if (!stuck)
        {
            stuck = 1;
            stuckSince = now - since;
            wl_log("controls: the controls thread has not run for %lu s (%s): a device's driver not answering? No "
                   "control is read meanwhile; ExitGame's keys still are",
                   since / 1000, g_stage);
            static int told; // what it waits for: the first times
            if (told++ < 2)
            {
                wl_log("controls: the threads:");
                wl_crash_log_threads();
            }
        }
        int down = exit_keys_pressed();
        if (down && !was && !wl_menu_is_open())
        {
            wl_log("controls: ExitGame: the game ends (the controls thread stuck)");
            TerminateProcess(GetCurrentProcess(), 0);
        }
        was = down;
    }
}

void wl_controls_load(const wchar_t *iniPath)
{
    if (!wl_inputs_count())
        return;
    wcsncpy_s(g_ini, MAX_PATH, iniPath, _TRUNCATE);
    write_defaults();
    load_bindings();
    g_ffbStrength = ffb_strength((int)GetPrivateProfileIntW(L"Config", L"FFB_Strength", 100, g_ini) / 100.0);
    g_ffbInvert = GetPrivateProfileIntW(L"Config", L"FFB_Invert", 0, g_ini) != 0;
    read_ffb_device();
}

int wl_controls_has_file(void)
{
    return g_ini[0] != 0;
}

void wl_controls_start(const wchar_t *iniPath)
{
    wl_controls_load(iniPath);
    if (!wl_inputs_count())
        return;
    g_ffbStopDone = CreateEventW(NULL, TRUE, FALSE, NULL);
    controls_alive();
    HANDLE t = CreateThread(NULL, 0, controls_thread, NULL, 0, NULL);
    if (t)
    {
        CloseHandle(t);
        if ((t = CreateThread(NULL, 0, controls_watch, NULL, 0, NULL)) != NULL)
            CloseHandle(t);
    }
}

// ------------------------------------------------------------------------------
// For the settings menu (menu.cpp), which runs on the game's render thread: the bindings as text,
// their capture, the force feedback settings. What the controls thread owns (the bindings, SDL)
// is changed by request and done in that thread.
// ------------------------------------------------------------------------------

static volatile LONG g_capturing; // a capture asked: g_captureDevice's input for a row of g_captureKind
static volatile LONG g_captureDevice;
static volatile LONG g_captureKind;
static volatile LONG g_captureDone;
static char g_captured[64];

int wl_controls_running(void)
{
    return g_running;
}

const char *wl_controls_player_name(int player)
{
    return player >= 0 && player < MAX_PLAYERS ? g_playerNames[player] : "";
}

int wl_controls_devices(WlControlDevice *out, int max)
{
    int n = 0;
    if (n < max)
    {
        memset(&out[n], 0, sizeof out[n]);
        out[n].player = -1;
        n++;
    }
    AcquireSRWLockShared(&g_devicesLock);
    for (int p = 0; p < MAX_PLAYERS && n < max; p++)
    {
        if (!g_players[p].joy)
            continue;
        WlControlDevice *d = &out[n++];
        d->player = p;
        d->gamepad = g_players[p].pad != NULL;
        d->ffb = g_hapticPlayer == p && g_haptic;
        snprintf(d->name, sizeof d->name, "%s", g_playerNames[p][0] ? g_playerNames[p] : "?");
    }
    ReleaseSRWLockShared(&g_devicesLock);
    return n;
}


static int controls_rows_read(const char *section, WlControlRow *rows, int max);


int wl_controls_rows(const char *section, WlControlRow *rows, int max)
{
    int n = controls_rows_read(section, rows, max);
    // What the game really uses: else a change made in the menu would have no effect in it
    wl_ctl_own_rows(g_ini, section, wl_game_name(), rows, n);
    wl_ctl_sort_rows(section, rows, n);
    return n;
}

static int controls_rows_read(const char *section, WlControlRow *rows, int max)
{
    if (!g_ini[0])
        return 0;
    int n = wl_ctl_read_rows(g_ini, section, rows, max);
    // The game's own actions the file lacks (no default line: Battle Gear 4's Item, Codemasters'
    // Pause...), unbound, so that a device's page can bind them too
    for (int i = 0; i < wl_inputs_count() && i < MAX_INPUTS && n < max; i++)
    {
        const WlInput *in = wl_input_at(i);
        if (!in->action || _stricmp(section_of(in), section))
            continue;
        char keys[3][96];
        int k = 0;
        snprintf(keys[k++], sizeof keys[0], "%s", in->action);
        if (in->type == WL_INPUT_AXIS)
        {
            snprintf(keys[k++], sizeof keys[0], "%s_Left", in->action);
            snprintf(keys[k++], sizeof keys[0], "%s_Right", in->action);
        }
        else if (in->type == WL_INPUT_ANALOG)
            snprintf(keys[k++], sizeof keys[0], "%s_Digital", in->action);
        for (int j = 0; j < k && n < max; j++)
        {
            int there = 0;
            for (int r = 0; r < n && !there; r++)
                there = !_stricmp(rows[r].key, keys[j]);
            if (there)
                continue;
            snprintf(rows[n].key, sizeof rows[n].key, "%s", keys[j]);
            rows[n].value[0] = 0;
            n++;
        }
    }
    return n;
}

void wl_controls_set_row(const char *section, const char *key, const char *value)
{
    if (!g_ini[0])
        return;
    int own; // the game's own key, the one it reads
    wl_ctl_write_row(g_ini, section, wl_game_name(), key, value, &own);
    wl_log("controls: [%s%s%s] %s = %s (settings menu)", section, own ? "." : "", own ? wl_game_name() : "", key, value);
    InterlockedExchange(&g_reload, 1);
}

int wl_controls_default_row(const char *section, const char *key, char *out, size_t size)
{
    return wl_ctl_default_row(section, key, out, size);
}

int wl_controls_input_state(const char *token, int *on, int *raw)
{
    *on = 0;
    *raw = 0;
    char t[192];
    snprintf(t, sizeof t, "%s", token);
    Source parts[MAX_COMBO];
    int count = 0;
    char *ctx = NULL;
    for (char *part = strtok_s(t, "+", &ctx); part && count < MAX_COMBO; part = strtok_s(NULL, "+", &ctx))
        if (wl_ctl_parse_source(part, &parts[count]))
            count++;
    if (!count)
        return 0;
    AcquireSRWLockShared(&g_devicesLock);
    int kind = 1;
    const Source *s = &parts[0];
    if (count == 1 && (s->kind == SRC_JOY_AXIS || s->kind == SRC_GC_AXIS) && s->part != PART_POSITIVE && s->part != PART_NEGATIVE)
    {
        Device *d = &g_players[s->player < MAX_PLAYERS ? s->player : 0];
        kind = d->joy ? 2 : 0;
        if (s->kind == SRC_JOY_AXIS && d->joy)
            *raw = SDL_GetJoystickAxis(d->joy, s->index);
        else if (d->pad)
            *raw = SDL_GetGamepadAxis(d->pad, (SDL_GamepadAxis)s->index);
    }
    else
    {
        *on = 1;
        for (int i = 0; i < count; i++)
            *on = *on && pressed(&parts[i]);
    }
    ReleaseSRWLockShared(&g_devicesLock);
    return kind;
}

void wl_controls_capture(int player, int kind)
{
    g_captureDone = 0;
    InterlockedExchange(&g_captureDevice, player);
    InterlockedExchange(&g_captureKind, kind);
    InterlockedExchange(&g_capturing, 1);
}

int wl_controls_capture_result(char *out, size_t size)
{
    if (!g_captureDone)
        return 0;
    snprintf(out, size, "%s", g_captured);
    g_captureDone = 0;
    return 1;
}

void wl_controls_capture_cancel(void)
{
    InterlockedExchange(&g_capturing, 0);
}

void wl_controls_ffb_settings(double *strength, int *invert)
{
    *strength = g_ffbStrength;
    *invert = g_ffbInvert;
}

void wl_controls_set_ffb(double strength, int invert)
{
    g_ffbStrength = ffb_strength(strength);
    g_ffbInvert = invert;
    g_ffbSerial--; // the current force is sent again with the new settings
    g_effectsSerial--;
    if (!g_ini[0])
        return;
    wchar_t v[16];
    swprintf(v, 16, L"%d", (int)(strength * 100 + 0.5));
    WritePrivateProfileStringW(L"Config", L"FFB_Strength", v, g_ini);
    WritePrivateProfileStringW(L"Config", L"FFB_Invert", invert ? L"1" : L"0", g_ini);
}

int wl_controls_ffb_device(char *out, size_t size)
{
    ffb_lock();
    snprintf(out, size, "%s", g_ffbDevice);
    int connected = !g_ffbDevice[0];
    for (int i = 0; i < g_ffbCount && !connected; i++)
        connected = same_device(g_ffbNames[i], g_ffbDevice);
    LeaveCriticalSection(&g_ffbLock);
    return connected;
}

int wl_controls_ffb_devices(char (*names)[128], int max)
{
    ffb_lock();
    int n = g_ffbCount < max ? g_ffbCount : max;
    for (int i = 0; i < n; i++)
        snprintf(names[i], 128, "%s", g_ffbNames[i]);
    LeaveCriticalSection(&g_ffbLock);
    return n;
}

void wl_controls_ffb_playing(char *out, size_t size)
{
    ffb_lock();
    snprintf(out, size, "%s", g_ffbPlaying);
    LeaveCriticalSection(&g_ffbLock);
}

void wl_controls_set_ffb_device(const char *name)
{
    char v[128];
    snprintf(v, sizeof v, "%s", name ? name : "");
    trim(v);
    ffb_lock();
    snprintf(g_ffbDevice, sizeof g_ffbDevice, "%s", _stricmp(v, "AUTO") ? v : "");
    LeaveCriticalSection(&g_ffbLock);
    InterlockedExchange(&g_ffbReopen, 1);
    wl_log("controls: FFB_Device = %s (settings menu)", v[0] && _stricmp(v, "AUTO") ? v : "AUTO");
    if (!g_ini[0])
        return;
    wchar_t w[128];
    MultiByteToWideChar(CP_UTF8, 0, v[0] ? v : "AUTO", -1, w, 128);
    WritePrivateProfileStringW(L"Config", L"FFB_Device", w, g_ini);
}

static WlCaptureBase g_base;

// The settings menu's capture (wl_controls_capture), controlsini.cpp's: the first input of the device
// asked that changes
static void capture_step(void)
{
    if (!g_capturing)
    {
        g_base.started = 0;
        return;
    }
    SDL_Joystick *joys[MAX_PLAYERS];
    for (int p = 0; p < MAX_PLAYERS; p++)
        joys[p] = g_players[p].joy;
    char found[64];
    if (wl_ctl_capture_step(&g_base, joys, g_captureDevice, g_captureKind, g_keyboardFocus, found, sizeof found))
    {
        snprintf(g_captured, sizeof g_captured, "%s", found);
        g_captureDone = 1;
        InterlockedExchange(&g_capturing, 0);
        wl_log("controls: captured %s", found);
    }
}
