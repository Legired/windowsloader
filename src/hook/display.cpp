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

// The game's window takes the mode's style and size, and the parts of its client area outside the
// picture are painted black. The picture is placed by Direct3D 9's Present itself (the swap chain
// made a COPY one, which takes a destination rectangle), by a child window the swap chain presents
// into (Direct3D 10 and 11, and a multisampled Direct3D 9 back buffer, whose swap chain cannot be a
// COPY one), or copied by windowsloader ([Display] PRESENT = GDI, and an OpenGL game drawing in
// windowsloader's framebuffer).

#include <windows.h>
#include <d3d9.h>
#include <dwmapi.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "agent.h"
#include "display.h"
#include "game.h"
#include "hooks.h"
#include "log.h"
#include "controls.h"
#include "menu.h"
#include "settings.h"
#include "vscreen.h"
#include "wlshared.h"

static volatile LONG g_aspect = WL_ASPECT_ORIGINAL;
static volatile LONG g_mode = WL_MODE_WINDOW;
static volatile LONG g_modeChosen = WL_MODE_WINDOW; // the one saved (F11 does not change it)
static volatile LONG g_cropPosition;                // -100..100
static volatile LONG g_cropBarrel;
static volatile LONG g_barrelCenter = 60;           // % of the frame
static volatile LONG g_barrelRadius = 50;           // % of the frame
static int g_width, g_height;      // internal resolution, 0 = AUTO
static int g_nextW, g_nextH;       // the one to save
static volatile LONG g_apply;      // the window must take the mode again
// Windows changed from the thread that owns them: Present may run on another (Unreal Engine 4's
// render thread, Crazy Ride), and SetWindowPos or a style change from there waits for the owner's
// messages, while the owner may be waiting for the render thread. The mode is then applied by the
// window procedure (this message posted), the child placed asynchronously.
static UINT g_applyMsg;
static int owns(HWND wnd)
{
    return GetWindowThreadProcessId(wnd, NULL) == GetCurrentThreadId();
}
static volatile LONG g_toggle;     // Alt+Enter: window <-> full screen
static volatile LONG g_repaint;    // the black bars must be painted again

static HWND g_wnd;
// The windows whose procedure is display_wndproc, each with the one it replaced: a game that makes
// its device again on another window keeps F11, KEEP_ACTIVE and the menu's keys there; a window
// destroyed is let go (WM_NCDESTROY)
static struct
{
    HWND wnd;
    WNDPROC proc;
    int unicode;
} g_procs[8];
static SRWLOCK g_procsLock = SRWLOCK_INIT;
static int g_bbW, g_bbH;           // the game's picture
static int g_copy;                 // the swap chain takes a destination rectangle
static HWND g_child;               // or it shows the picture in this child window (Direct3D 11, a multisampled Direct3D 9 one)
static int g_childDxgi;            // that child shows a DXGI swap chain's picture (else Direct3D 9's)
static int g_gdiSetting;           // [Display] PRESENT: GDI (1) or DIRECT (0, the default)
static int g_gdi;                  // windowsloader copies the picture itself, by GDI
static RECT g_childRect;
static int g_appliedMode = -1;
// Full screen and borderless: the window's place, size and style windowsloader gave it, kept
// against the game's own changes (display_wndproc)
static volatile LONG g_keepWindow;
static RECT g_keptRect;
// The game window's menu bar ("File", Sega Racing Classic's), taken off in full screen and
// borderless, given back in a window
static HMENU g_menu;
static RECT g_dest, g_client;      // what shows the picture in the client area, and that area
static RECT g_pic;                 // the whole picture's place (beyond g_dest when it is cropped)
static RECT g_src;                 // the back buffer's part shown (Direct3D 9's Present, cropped)
static int g_full = 1;             // the picture is the whole client area
static int g_glPicture;            // an OpenGL game whose picture windowsloader copies into its window (glhook.cpp)
static int g_glBelow;              // rows of that window below the screen (apply_mode), left out of the layout
static int g_hidden;               // a program of the cabinet's that shows nothing (wl_display_hidden)
static int g_monitor;              // [Display] MONITOR: Windows' display n, 0 the window's own

struct MonitorFind
{
    const wchar_t *name;
    HMONITOR found;
};

static BOOL CALLBACK monitor_find(HMONITOR m, HDC, LPRECT, LPARAM p)
{
    MonitorFind *f = (MonitorFind *)p;
    MONITORINFOEXW mi;
    mi.cbSize = sizeof mi;
    if (GetMonitorInfoW(m, &mi) && !_wcsicmp(mi.szDevice, f->name))
    {
        f->found = m;
        return FALSE;
    }
    return TRUE;
}

// The screen the window goes on: [Display] MONITOR's (Windows' \\.\DISPLAYn), or the one it is on
static HMONITOR chosen_monitor(void)
{
    if (g_monitor)
    {
        wchar_t name[32];
        swprintf(name, 32, L"\\\\.\\DISPLAY%d", g_monitor);
        MonitorFind f = {name, NULL};
        EnumDisplayMonitors(NULL, NULL, monitor_find, (LPARAM)&f);
        if (f.found)
            return f.found;
        static int told;
        if (!told++)
            wl_log("display: MONITOR %d: no such screen, the window's own", g_monitor);
    }
    return MonitorFromWindow(g_wnd, MONITOR_DEFAULTTOPRIMARY);
}
static int g_windowVsync = 1;      // [Display] WINDOW_VSYNC: a game in a window waits for the screen in its Present
static volatile LONG g_vsync;      // [Display] VSYNC (WlVsync)
static const char *const g_vsyncNames[WL_VSYNC_COUNT] = {"GAME", "ON", "OFF"};
static volatile LONG g_showFrame;  // [Display] SHOW_FRAME: the frame's number in the window's title
static volatile LONG g_keepActive = 1; // [Display] KEEP_ACTIVE: the game never told it lost the activation
static int g_hideCursor = 1;           // [Display] HIDE_CURSOR: no mouse pointer over a full screen picture
static int g_glComposed;               // [Display] GL_COMPOSED: the OpenGL full screen window one row taller than the screen
static int g_keepFront;                // [Display] KEEP_FRONT: the window put back in front for the whole game

static const char *g_aspectNames[WL_ASPECT_COUNT] = {"ORIGINAL", "4:3", "16:9", "4:3_LETTERBOX", "4:3_STRETCH", "16:9_STRETCH", "4:3_CROP", "16:9_CROP", "21:9"};
static const char *g_modeNames[WL_MODE_COUNT] = {"WINDOW", "WINDOW_STRETCH", "FULLSCREEN", "FULLSCREEN_STRETCH", "BORDERLESS", "BORDERLESS_STRETCH"};

// ------------------------------------------------------------------------------
// windowsloader.ini
// ------------------------------------------------------------------------------

static const char *g_defaults =
    "# windowsloader settings, the same keys as linuxloader.ini. A line starting with # is a comment. A\r\n"
    "# setting missing from this file takes its default; the comments and settings missing are added back\r\n"
    "# at the next start, the values written here are kept. The launcher's --set SECTION.KEY:VALUE (with an\r\n"
    "# equals sign for the colon) overrides a setting for one start without writing it here.\r\n"
    "# Other sections: [Game.<short name>] holds a game's own options (the settings menu's game options\r\n"
    "# page writes them); [ForceFeedback] FFB_DEVICE, when given, overrides controls.ini's FFB_Device.\r\n"
    "\r\n"
    "[Display]\r\n"
    "# Render width of the game, in pixels: AUTO keeps the game's own setting. Read when the game starts,\r\n"
    "# for the games whose module can set it. Default: AUTO\r\n"
    "WIDTH = AUTO\r\n"
    "\r\n"
    "# Render height of the game, in pixels, with WIDTH: AUTO keeps the game's own setting. Default: AUTO\r\n"
    "HEIGHT = AUTO\r\n"
    "\r\n"
    "# Shape of the picture: ORIGINAL (the game's render resolution); 4:3 or 16:9 (that frame, the picture\r\n"
    "# whole inside at its own shape, black bars where the shapes differ; 4:3_LETTERBOX is 4:3); 4:3_STRETCH\r\n"
    "# or 16:9_STRETCH (the picture fills the frame, deformed); 4:3_CROP or 16:9_CROP (the picture fills the\r\n"
    "# frame, cut on the sides or above and below); 21:9 (that frame, the picture inside: the games with a\r\n"
    "# wide picture draw their race at 16:9 or 21:9 wide, more of it on the sides; the screen's own shape\r\n"
    "# when it is wider than 2.2:1). Default: ORIGINAL\r\n"
    "ASPECT_RATIO = ORIGINAL\r\n"
    "\r\n"
    "# The part a cropped aspect ratio keeps: -100 (left or top) to 100 (right or bottom), 0 the middle.\r\n"
    "# Default: 0\r\n"
    "CROP_POSITION = 0\r\n"
    "\r\n"
    "# Cropped aspect ratios: true bends the parts they would cut onto the frame's edges, as on a cylinder\r\n"
    "# seen from the front, so the whole picture stays visible (with PRESENT set to GDI only). Default: false\r\n"
    "CROP_BARREL = false\r\n"
    "\r\n"
    "# With CROP_BARREL: the middle of the frame shown undistorted, in % of the frame (0 to 100). Default: 60\r\n"
    "BARREL_CENTER = 60\r\n"
    "\r\n"
    "# With CROP_BARREL: the cylinder's radius in % of the frame (1 to 1000); small bends hard at the edge,\r\n"
    "# large compresses evenly. Default: 50\r\n"
    "BARREL_RADIUS = 50\r\n"
    "\r\n"
    "# WINDOW: a window at the aspect ratio, square pixels. WINDOW_STRETCH: the picture fills the window,\r\n"
    "# which can be resized. FULLSCREEN: the whole screen, switched to its smallest mode holding the game's\r\n"
    "# picture, at the aspect ratio between black bars. FULLSCREEN_STRETCH: the same, the picture fills it.\r\n"
    "# BORDERLESS and BORDERLESS_STRETCH: the same in a window covering the screen at the desktop's\r\n"
    "# resolution (full screen window). F11 or Alt+Enter: window / full screen. Default: WINDOW\r\n"
    "DISPLAY_MODE = WINDOW\r\n"
    "\r\n"
    "# Direct3D 9, 10 and 11 games in a window. DIRECT: the game's own Present, at full speed. GDI:\r\n"
    "# windowsloader copies the picture into the window itself, much slower (each frame read back), for a PC\r\n"
    "# that shows nothing of DIRECT (a laptop whose screen is on another graphics chip than the game's).\r\n"
    "# Default: DIRECT\r\n"
    "PRESENT = DIRECT\r\n"
    "\r\n"
    "# Set to true to show the number of the frame presented in the window's title, beside the frames per\r\n"
    "# second (4 times a second): a game that stops presenting keeps its last number. Default: false\r\n"
    "SHOW_FRAME = false\r\n"
    "\r\n"
    "# true: the game is never told its window lost the activation (another program's window in front), and\r\n"
    "# runs on as on a cabinet; the games that pause then (Sega Rally 3, Battle Gear 4) froze until their\r\n"
    "# window was clicked. false: the game told, as Windows does. Default: true\r\n"
    "KEEP_ACTIVE = true\r\n"
    "\r\n"
    "# true: the mouse pointer is hidden over the game's picture in the full screen and borderless modes\r\n"
    "# (shown while the settings menu is open, and in a window). false: always shown. Default: true\r\n"
    "HIDE_CURSOR = true\r\n"
    "\r\n"
    "# true (a cabinet): the game's window is put back in front, for the whole game, whenever another\r\n"
    "# window (a console, the frontend, a message, a return to Windows) keeps it behind for 3 seconds.\r\n"
    "# A program that takes the focus under the full screen (its window not seen, the keys gone to it)\r\n"
    "# gives it back at once; Windows' screen capture (Print Screen, Win+Shift+S) is left in front.\r\n"
    "# false: only while the game starts (its first 10 seconds), as a PC's game: a program chosen after\r\n"
    "# that (Alt+Tab) comes over the full screen, and the game over it again once it has the front back.\r\n"
    "# Default: false\r\n"
    "KEEP_FRONT = false\r\n"
    "# true: an OpenGL game's full screen or borderless window is one row taller than the screen (that row\r\n"
    "# below it), so that Windows composes it: some drivers (NVIDIA's) show a window exactly the screen's\r\n"
    "# size without the desktop, and Windows' screenshot (Print Screen, Win+Shift+S) then gets the window\r\n"
    "# under it. The composition may add a frame of delay; a screen placed below shows the row. Default: false\r\n"
    "GL_COMPOSED = false\r\n"
    "# The screen the game is shown on: AUTO, the one its window opens on (the main one, mostly); 1, 2...:\r\n"
    "# Windows' display n (\\\\.\\DISPLAYn, its number in Windows' display settings). Default: AUTO\r\n"
    "MONITOR = AUTO\r\n"
    "\r\n"
    "# Set to true to log every 10 s where the game's time between two frames goes (Present, its Sleep and\r\n"
    "# waits and who calls them, its CPU, the rest), to find what holds a game under 60 fps. A Direct3D 11\r\n"
    "# game: what each frame over 100 ms waited for, and where its threads were. Default: false\r\n"
    "FRAME_STATS = false\r\n"
    "\r\n"
    "# false: a Direct3D 9 game kept in a window (WINDOW, BORDERLESS) presents without waiting for the\r\n"
    "# screen's refresh (its interval IMMEDIATE); Windows' compositor still shows whole frames, at the\r\n"
    "# screen's rate. For a game held under 60 fps by its Present's wait. Default: true\r\n"
    "WINDOW_VSYNC = true\r\n"
    "\r\n"
    "# The wait for the screen's refresh. GAME: the one the game asks. ON: every frame waits for the\r\n"
    "# screen even when the game asks none (no tearing, a game that presents too fast held to the screen's\r\n"
    "# rate). OFF: no wait. Direct3D 11 at once, Direct3D 9 at the game's next start. Default: GAME\r\n"
    "VSYNC = GAME\r\n"
    "\r\n"
    "[Input]\r\n"
    "# The settings menu's controls page numbers a joystick's buttons from 1, as Windows and vJoy do (true),\r\n"
    "# or from 0, as SDL and controls.ini do (false). controls.ini keeps SDL's numbers either way: \"Bouton 1\"\r\n"
    "# is JOY0_BUTTON_0 there. Default: true\r\n"
    "BUTTONS_FROM_ONE = true\r\n"
    "# true: the keyboard's keys (ExitGame's Escape too) are read even while another program's window is in\r\n"
    "# front (a cabinet's front end); the joysticks always are. false: only while the game's is. Default: false\r\n"
    "KEYBOARD_BACKGROUND = false\r\n"
    "\r\n"
    "[Emulation]\r\n"
    "# true: the game's JVS I/O board is emulated (the controls). false: the game's JVS port goes to a real\r\n"
    "# board on the PC's serial port JVS_PATH ([Paths]). Default: true\r\n"
    "EMULATE_JVS = true\r\n"
    "\r\n"
    "# true: the game's other serial boards are emulated (a wheel's or a motor's board). false: the game's\r\n"
    "# COM<n> goes to a real board on the PC's port SERIAL_<n>_PATH ([Paths]). Default: true\r\n"
    "EMULATE_DRIVEBOARD = true\r\n"
    "\r\n"
    "# AUTO: no camera for the game, unless its own camera option ([Game.<name>] CAMERA) chooses one.\r\n"
    "# true: the game gets the PC's cameras. false: never (a game with an emulated camera gets that one).\r\n"
    "# Default: AUTO\r\n"
    "CAMERA = AUTO\r\n"
    "\r\n"
    "[Network]\r\n"
    "# The keychip your online server gave this cabinet, for a server that refuses the ones it does not know:\r\n"
    "# the 11 characters it shows, A69E01K0427, or the full 16, A69E-01K04270000. Only for a game with its\r\n"
    "# online server set (TITLE_HOST, AUTH_SERVER or ARCSERVER). KEYCHIP in a game's [Game.<short name>] section\r\n"
    "# wins over this one. Empty: the games' made-up ones. Default: empty\r\n"
    "KEYCHIP =\r\n"
    "\r\n"
    "[Paths]\r\n"
    "# The folder everything is written to (or --write-dir); the launcher's and the games' folders are then\r\n"
    "# only read. Its root holds windowsloader.ini and controls.ini (copied there the first time) and the log,\r\n"
    "# WRITE_DIR\\<game> what the game writes: its own files under their drive's letter, AppData in appdata, the\r\n"
    "# temporary folder in temp, ProgramData in programdata, Windows' in windows; for a write filter (UWF) on the\r\n"
    "# whole disk but this folder, or games on a share. Once it is set, the windowsloader.ini and controls.ini\r\n"
    "# read are the copies in that folder: change those, not the ones beside the launcher. Relative to the\r\n"
    "# launcher's folder, or a full path. Empty: everything is written in its usual place. A folder that\r\n"
    "# cannot be written: nothing is written at all, the usual files only read, no log, a notice on the screen;\r\n"
    "# but for the files named in TEMP_WRITES (and those the game's module names), kept in working copies in\r\n"
    "# Windows' temporary folder during the run, then removed.\r\n"
    "# For Example: C:\\Games\\Saves\\windowsloader. Default: empty\r\n"
    "WRITE_DIR = \"\"\r\n"
    "# With a write folder (or --seed-dir): SEED_DIR\\<game> holds the files WRITE_DIR\\<game> starts with, in\r\n"
    "# the same tree (its settings, calibration, free play, a cabinet's link ID), each copied there at the\r\n"
    "# game's start when it is absent; a file already there is never replaced. Relative to the launcher's\r\n"
    "# folder, or a full path. Empty: none. For Example: saves_single. Default: empty\r\n"
    "SEED_DIR = \"\"\r\n"
    "# A write folder that cannot be written: the files a game cannot run without, by their names' wildcards,\r\n"
    "# \";\" between them (* and ?), written to working copies in %TEMP%\\windowsloader-nosave-<pid>, read back\r\n"
    "# during the run and removed at the end (or at the next start). Wangan Midnight's *BK_*.bin are named by\r\n"
    "# its module. For Example: *.nvr;settings.ini. Default: empty\r\n"
    "TEMP_WRITES = \"\"\r\n"
    "\r\n"
    "# With EMULATE_JVS false: the PC's serial port of the real JVS board, COM7 for instance. Likewise\r\n"
    "# SERIAL_<n>_PATH (SERIAL_1_PATH, SERIAL_2_PATH...) for the game's COM<n> with EMULATE_DRIVEBOARD false;\r\n"
    "# the settings menu's boards part writes them. Default: empty\r\n"
    "JVS_PATH =\r\n"
    "\r\n"
    "[Outputs]\r\n"
    "# Set to true to send lamps and drive board data over the network, MAME style (BackForceFeeder,\r\n"
    "# MAMEHooker...). Default: false\r\n"
    "OUTPUTS_NETWORK = false\r\n"
    "\r\n"
    "# How they are sent: NETWORK (TCP/UDP below) or WINDOWS (window messages as MAME's Windows version\r\n"
    "# sends them, for older tools that read only those). One or the other. Default: NETWORK\r\n"
    "OUTPUTS_MODE = NETWORK\r\n"
    "\r\n"
    "# TCP port the outputs server listens on. Default: 8000\r\n"
    "OUTPUTS_NETWORK_PORT = 8000\r\n"
    "\r\n"
    "# UDP port on 127.0.0.1 that gets a start announcement (0 to disable). Default: 8001\r\n"
    "OUTPUTS_NETWORK_UDP_PORT = 8001\r\n"
    "\r\n"
    "[ForceFeedback]\r\n"
    "# Gain of the constant forces (the torque the game computes, a ramp), in percent, 0 (off) to 200, under\r\n"
    "# controls.ini's FFB_Strength. Default: 100\r\n"
    "FFB_GAIN_CONSTANT = 100\r\n"
    "\r\n"
    "# Gain of the springs (also those windowsloader makes from a stiffness and a position), percent, 0 to 200.\r\n"
    "# Default: 100\r\n"
    "FFB_GAIN_SPRING = 100\r\n"
    "\r\n"
    "# Gain of the dampers (friction, inertia, a brake against the wheel's movement), percent, 0 to 200.\r\n"
    "# Default: 100\r\n"
    "FFB_GAIN_DAMPER = 100\r\n"
    "\r\n"
    "# Gain of the vibrations (a sine or another periodic wave, a shake), percent, 0 to 200. Default: 100\r\n"
    "FFB_GAIN_SINE = 100\r\n"
    "\r\n"
    "[Launcher]\r\n"
    "# Set to true to find why a game stops while it starts: it is started under the launcher as its debugger,\r\n"
    "# which writes the DLLs it loads, its errors and a crash's place in <log>.debug.log beside the log, and a\r\n"
    "# minidump in <log>.crash.dmp (or --debug). A game that checks for a debugger may run otherwise. Default: false\r\n"
    "DEBUG = false\r\n"
    "\r\n"
    "# Folder the game picker lists when windowsloader starts without a game (empty: a games folder next to\r\n"
    "# the program, or one or two levels up). Default: empty\r\n"
    "GAMES_DIR =\r\n"
    "\r\n"
    "# Set to false on a public cabinet: Tab no longer opens the settings over a running game (which pauses\r\n"
    "# it). Default: true\r\n"
    "SETTINGS_MENU = true\r\n"
    "\r\n"
    "# The picker's and the settings menu's language: AUTO (Windows' own: French, else its lang\\<code>.po when\r\n"
    "# there is one, else English), fr, en, or the code of another lang\\<code>.po beside the launcher.\r\n"
    "# Default: AUTO\r\n"
    "LANGUAGE = AUTO\r\n"
    "\r\n"
    "# The log, windowsloader.log (for debugging), beside the launcher, or at the write folder's root, made\r\n"
    "# anew at each start: false for none. From the next start. Default: true\r\n"
    "LOG = true\r\n";

// The names without case, a space for the underscore ("4:3 crop", as linuxloader reads them)
static int name_index(const char *const *names, int count, const char *value, int def)
{
    char v[64];
    snprintf(v, sizeof v, "%s", value);
    for (char *c = v; *c; c++)
        if (*c == ' ')
            *c = '_';
    for (int i = 0; i < count; i++)
        if (!_stricmp(v, names[i]))
            return i;
    return def;
}

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static int placed(void);

// The game's own GetClientRect (its imports): its window at its picture's size once windowsloader
// places the picture. A game that follows its window's size (Battle Gear 4, DXUT's way: a Reset at
// the client area's size after each WM_SIZE) would else take each size windowsloader gives the
// window, and the window then the picture's new shape, growing at each turn
static BOOL(WINAPI *oGetClientRect)(HWND, LPRECT);
static BOOL WINAPI game_GetClientRect(HWND wnd, LPRECT r)
{
    if (wnd && wnd == g_wnd && r && g_bbW > 0 && g_bbH > 0 && placed())
    {
        SetRect(r, 0, 0, g_bbW, g_bbH);
        return TRUE;
    }
    // Before that, a window Windows made smaller than asked (larger than the screen): the size asked,
    // that of its back buffer (d3d9hook.cpp's asked_size). Chase H.Q. 2 (RenderWare) reads it before
    // making its device and would draw in 800x231 at the top of its 800x600 on a 1920x240 screen
    BOOL ok = oGetClientRect(wnd, r);
    int w, h;
    if (ok && r && !placed() && wl_window_asked_client(wnd, &w, &h) && (r->right < w || r->bottom < h))
        SetRect(r, 0, 0, w, h);
    return ok;
}

// The same for a game whose Direct3D is a module's of its own, loaded later (its name, by the game's
// module): patched at its first device, when the game is told another screen (vscreen.h)
static const wchar_t *g_rectModule;

void wl_display_window_is_picture(const wchar_t *module)
{
    g_rectModule = module;
}

static void patch_rect_module(void)
{
    HMODULE m = g_rectModule && wl_vscreen_size(NULL, NULL) ? GetModuleHandleW(g_rectModule) : NULL;
    if (!m)
        return;
    BOOL(WINAPI * was)(HWND, LPRECT) = NULL;
    if (wl_patch_iat(m, "user32.dll", "GetClientRect", (void *)game_GetClientRect, (void **)&was))
        wl_log("display: %ls's GetClientRect gives the game's window at its picture's size", g_rectModule);
    if (was && !oGetClientRect)
        oGetClientRect = was;
    g_rectModule = NULL;
}

void wl_display_load(void)
{
    if (g_wl.windowed && wl_patch_iat(GetModuleHandleW(NULL), "user32.dll", "GetClientRect", (void *)game_GetClientRect, (void **)&oGetClientRect))
        wl_log("display: the game's GetClientRect gives its window at its picture's size");
    // Written with the defaults when missing; else the settings and comments it lacks added
    wl_settings_merge(g_defaults);
    char v[64];
    wl_settings_get("Display", "ASPECT_RATIO", "ORIGINAL", v, sizeof v);
    g_aspect = name_index(g_aspectNames, WL_ASPECT_COUNT, v, WL_ASPECT_ORIGINAL);
    wl_settings_get("Display", "DISPLAY_MODE", "WINDOW", v, sizeof v);
    g_mode = g_modeChosen = name_index(g_modeNames, WL_MODE_COUNT, v, WL_MODE_WINDOW);
    g_cropPosition = clamp(wl_settings_get_int("Display", "CROP_POSITION", 0), -100, 100);
    g_cropBarrel = wl_settings_get_bool("Display", "CROP_BARREL", 0);
    g_barrelCenter = clamp(wl_settings_get_int("Display", "BARREL_CENTER", 60), 0, 100);
    g_barrelRadius = clamp(wl_settings_get_int("Display", "BARREL_RADIUS", 50), 1, 1000);
    // DIRECT by default: GDI, for the PCs that show nothing of DIRECT, has each frame read back and
    // drawn by the processor, too slow for 60 frames a second on an arcade PC (Sega Rally 3)
    wl_settings_get("Display", "PRESENT", "DIRECT", v, sizeof v);
    g_gdiSetting = !_stricmp(v, "GDI");
    g_showFrame = wl_settings_get_bool("Display", "SHOW_FRAME", 0);
    g_keepActive = wl_settings_get_bool("Display", "KEEP_ACTIVE", 1);
    g_hideCursor = wl_settings_get_bool("Display", "HIDE_CURSOR", 1);
    g_keepFront = wl_settings_get_bool("Display", "KEEP_FRONT", 0);
    g_glComposed = wl_settings_get_bool("Display", "GL_COMPOSED", 0);
    if (g_glComposed)
        wl_log("display: GL_COMPOSED true: an OpenGL full screen window one row taller than the screen, composed by Windows");
    g_windowVsync = wl_settings_get_bool("Display", "WINDOW_VSYNC", 1);
    if (!g_windowVsync)
        wl_log("display: WINDOW_VSYNC false: a game in a window presents without waiting for the screen");
    wl_settings_get("Display", "VSYNC", "GAME", v, sizeof v);
    g_vsync = name_index(g_vsyncNames, WL_VSYNC_COUNT, v, WL_VSYNC_GAME);
    if (g_vsync != WL_VSYNC_GAME)
        wl_log("display: VSYNC %s: %s", g_vsyncNames[g_vsync],
               g_vsync == WL_VSYNC_ON ? "every frame waits for the screen" : "no frame waits for the screen");
    char mon[16];
    wl_settings_get("Display", "MONITOR", "AUTO", mon, sizeof mon);
    g_monitor = atoi(mon) > 0 ? atoi(mon) : 0;
    if (g_monitor)
        wl_log("display: MONITOR %d (\\\\.\\DISPLAY%d)", g_monitor, g_monitor);
    g_width = wl_settings_get_int("Display", "WIDTH", 0);
    g_height = wl_settings_get_int("Display", "HEIGHT", 0);
    if (g_width <= 0 || g_height <= 0)
        g_width = g_height = 0;
    g_nextW = g_width;
    g_nextH = g_height;
    char res[32] = "AUTO";
    if (g_width)
        snprintf(res, sizeof res, "%dx%d", g_width, g_height);
    wl_log("display: ASPECT_RATIO %s (CROP_POSITION %ld, CROP_BARREL %s, BARREL_CENTER %ld, BARREL_RADIUS %ld), DISPLAY_MODE %s, resolution %s, "
           "picture %s%s",
           g_aspectNames[g_aspect], g_cropPosition, g_cropBarrel ? "true" : "false", g_barrelCenter, g_barrelRadius, g_modeNames[g_mode], res,
           g_gdiSetting ? "copied by GDI (PRESENT = GDI)" : "presented by the game (PRESENT = DIRECT)",
           g_showFrame ? ", the frame's number in the title (SHOW_FRAME)" : "");
    wl_log("display: KEEP_ACTIVE %s, HIDE_CURSOR %s, KEEP_FRONT %s", g_keepActive ? "true (the game never told its window lost the activation)" : "false",
           g_hideCursor ? "true" : "false", g_keepFront ? "true (the window put back in front for the whole game)" : "false");
}

int wl_display_save(const wchar_t *file)
{
    char n[16];
    int ok = wl_settings_write(file, "Display", "ASPECT_RATIO", g_aspectNames[g_aspect]);
    snprintf(n, sizeof n, "%ld", g_cropPosition);
    ok &= wl_settings_write(file, "Display", "CROP_POSITION", n);
    ok &= wl_settings_write(file, "Display", "CROP_BARREL", g_cropBarrel ? "true" : "false");
    snprintf(n, sizeof n, "%ld", g_barrelCenter);
    ok &= wl_settings_write(file, "Display", "BARREL_CENTER", n);
    snprintf(n, sizeof n, "%ld", g_barrelRadius);
    ok &= wl_settings_write(file, "Display", "BARREL_RADIUS", n);
    ok &= wl_settings_write(file, "Display", "DISPLAY_MODE", g_modeNames[g_modeChosen]);
    ok &= wl_settings_write(file, "Display", "SHOW_FRAME", g_showFrame ? "true" : "false");
    ok &= wl_settings_write(file, "Display", "KEEP_ACTIVE", g_keepActive ? "true" : "false");
    ok &= wl_settings_write(file, "Display", "VSYNC", g_vsyncNames[g_vsync]);
    snprintf(n, sizeof n, "%d", g_nextW);
    ok &= wl_settings_write(file, "Display", "WIDTH", g_nextW > 0 ? n : "AUTO");
    snprintf(n, sizeof n, "%d", g_nextH);
    ok &= wl_settings_write(file, "Display", "HEIGHT", g_nextH > 0 ? n : "AUTO");
    char u[MAX_PATH * 2];
    wl_log("display: settings saved to %s%s", wl_u8(file, u, sizeof u), ok ? "" : " (failed)");
    return ok;
}

int wl_display_aspect_by_name(const char *name)
{
    return name_index(g_aspectNames, WL_ASPECT_COUNT, name, -1);
}

int wl_display_mode_by_name(const char *name)
{
    return name_index(g_modeNames, WL_MODE_COUNT, name, -1);
}

const char *wl_display_aspect_name(int aspect)
{
    return aspect >= 0 && aspect < WL_ASPECT_COUNT ? g_aspectNames[aspect] : "?";
}

const char *wl_display_mode_name(int mode)
{
    return mode >= 0 && mode < WL_MODE_COUNT ? g_modeNames[mode] : "?";
}

int wl_display_aspect(void)
{
    return g_aspect;
}

int wl_display_mode(void)
{
    return g_mode;
}

void wl_display_set(int aspect, int mode)
{
    if (aspect < 0 || aspect >= WL_ASPECT_COUNT || mode < 0 || mode >= WL_MODE_COUNT)
        return;
    InterlockedExchange(&g_aspect, aspect);
    InterlockedExchange(&g_mode, mode);
    InterlockedExchange(&g_modeChosen, mode);
    InterlockedExchange(&g_apply, 1);
}

void wl_display_crop(int *position, int *barrel, int *center, int *radius)
{
    *position = g_cropPosition;
    *barrel = g_cropBarrel;
    *center = g_barrelCenter;
    *radius = g_barrelRadius;
}

void wl_display_set_crop(int position, int barrel, int center, int radius)
{
    InterlockedExchange(&g_cropPosition, clamp(position, -100, 100));
    InterlockedExchange(&g_cropBarrel, barrel != 0);
    InterlockedExchange(&g_barrelCenter, clamp(center, 0, 100));
    InterlockedExchange(&g_barrelRadius, clamp(radius, 1, 1000));
    InterlockedExchange(&g_repaint, 1);
}

int wl_display_window_vsync(void)
{
    return g_windowVsync;
}

int wl_display_vsync(void)
{
    return (int)g_vsync;
}

void wl_display_set_vsync(int vsync)
{
    if (vsync >= 0 && vsync < WL_VSYNC_COUNT && InterlockedExchange(&g_vsync, vsync) != vsync)
        wl_log("display: VSYNC %s (the menu)", g_vsyncNames[vsync]);
}

int wl_display_show_frame(void)
{
    return g_showFrame != 0;
}

void wl_display_set_show_frame(int on)
{
    InterlockedExchange(&g_showFrame, on != 0);
}

static int g_internalSupported;

int wl_display_keep_active(void)
{
    return g_keepActive != 0;
}

void wl_display_set_keep_active(int on)
{
    InterlockedExchange(&g_keepActive, on != 0);
}

void wl_display_set_internal_supported(int supported)
{
    g_internalSupported = supported;
}

int wl_display_internal_supported(void)
{
    return g_internalSupported;
}

static int g_wideSupported;

void wl_display_set_wide_supported(int supported)
{
    g_wideSupported = supported;
}

int wl_display_wide_supported(void)
{
    return g_wideSupported;
}

void wl_display_screen_mode(int *width, int *height)
{
    char mon[16];
    wchar_t name[32];
    wl_settings_get("Display", "MONITOR", "AUTO", mon, sizeof mon); // a game's module may ask before wl_display_load
    swprintf(name, 32, L"\\\\.\\DISPLAY%d", atoi(mon));
    // (GetSystemMetrics gives a DPI-unaware game the scaled size)
    DEVMODEW dm = {};
    dm.dmSize = sizeof dm;
    if ((atoi(mon) > 0 && EnumDisplaySettingsW(name, ENUM_CURRENT_SETTINGS, &dm)) || EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &dm))
    {
        *width = (int)dm.dmPelsWidth;
        *height = (int)dm.dmPelsHeight;
        return;
    }
    *width = GetSystemMetrics(SM_CXSCREEN);
    *height = GetSystemMetrics(SM_CYSCREEN);
}

void wl_display_internal(int *width, int *height)
{
    *width = g_width;
    *height = g_height;
}

void wl_display_internal_next(int *width, int *height)
{
    *width = g_nextW;
    *height = g_nextH;
}

void wl_display_set_internal(int width, int height)
{
    // The game reads its resolution once, when it starts: g_width / g_height stay as they are
    g_nextW = width > 0 && height > 0 ? width : 0;
    g_nextH = width > 0 && height > 0 ? height : 0;
}

// ------------------------------------------------------------------------------
// Placing the window and the picture
// ------------------------------------------------------------------------------

// A DXGI swap chain shows the picture, in windowsloader's child window
int wl_display_dxgi_shown(void)
{
    return g_child && g_childDxgi;
}

// A Direct3D 9 swap chain shows the picture in windowsloader's child window
static int d3d9_child(void)
{
    return g_child && !g_childDxgi;
}

// The picture is placed by windowsloader (else it fills the window whatever the layout)
static int placed(void)
{
    return g_copy || g_child || g_gdi;
}

// Shape of the frame the picture is shown in
static double frame_aspect(void)
{
    int a = g_aspect;
    if (a == WL_ASPECT_21_9 && !g_wideSupported) // the setting shared with a wide game: 16:9 here
        a = WL_ASPECT_16_9;
    if (a == WL_ASPECT_4_3 || a == WL_ASPECT_4_3_LETTERBOX || a == WL_ASPECT_4_3_STRETCH || a == WL_ASPECT_4_3_CROP)
        return 4.0 / 3.0;
    if (a == WL_ASPECT_16_9 || a == WL_ASPECT_16_9_STRETCH || a == WL_ASPECT_16_9_CROP)
        return 16.0 / 9.0;
    if (a == WL_ASPECT_21_9) // an ultra wide picture at its own shape (3440x1440's 2.39), else 64:27
        return g_bbH > 0 && g_bbW > 2.2 * g_bbH ? (double)g_bbW / g_bbH : 64.0 / 27.0;
    return g_bbH > 0 ? (double)g_bbW / g_bbH : 16.0 / 9.0;
}

// How the picture takes the frame: whole inside at its shape (bars), filling it (deformed, or the
// game's own shape), cut, or cut with the cut parts bent onto the edges
enum
{
    VIEW_FIT,
    VIEW_FILL,
    VIEW_CROP,
    VIEW_BARREL
};

static int view_kind(void)
{
    int a = g_aspect;
    if (a == WL_ASPECT_4_3 || a == WL_ASPECT_16_9 || a == WL_ASPECT_4_3_LETTERBOX || a == WL_ASPECT_21_9)
        return VIEW_FIT;
    if (a != WL_ASPECT_4_3_CROP && a != WL_ASPECT_16_9_CROP)
        return VIEW_FILL;
    if (g_gdi)
        return g_cropBarrel ? VIEW_BARREL : VIEW_CROP;
    // The game's own Present: Direct3D 9 shows a part of its back buffer (no bend); one into the child
    // window (Direct3D 10 and 11, a multisampled Direct3D 9) fills it: the whole picture between bars.
    // OpenGL's copy is cut to the frame (no bend)
    return g_copy || g_glPicture ? VIEW_CROP : VIEW_FIT;
}

// The part of a w x h picture a crop keeps, CROP_POSITION's (the middle's when centred)
static RECT crop_source(int w, int h, int centred)
{
    RECT r = {0, 0, w, h};
    double own = h > 0 ? (double)w / h : 1, frameShape = frame_aspect();
    double kept = centred ? 0.5 : (g_cropPosition + 100) / 200.0; // 0 left or top, 1 right or bottom
    if (own > frameShape + 1e-6) // too wide: the sides go
    {
        int cw = (int)floor(h * frameShape + 0.5);
        r.left = (int)floor((w - cw) * kept + 0.5);
        r.right = r.left + cw;
    }
    else if (own < frameShape - 1e-6) // too tall: above and below go
    {
        int ch = (int)floor(w / frameShape + 0.5);
        r.top = (int)floor((h - ch) * kept + 0.5);
        r.bottom = r.top + ch;
    }
    return r;
}

// The largest rectangle of the given shape centred in w x h
static RECT fit(int w, int h, double aspect)
{
    RECT r;
    int fw = w, fh = (int)floor(w / aspect + 0.5);
    if (fh > h)
    {
        fh = h;
        fw = (int)floor(h * aspect + 0.5);
    }
    r.left = (w - fw) / 2;
    r.top = (h - fh) / 2;
    r.right = r.left + fw;
    r.bottom = r.top + fh;
    return r;
}

static void layout(void)
{
    GetClientRect(g_wnd, &g_client);
    if (g_glBelow && g_client.bottom > g_glBelow)
        g_client.bottom -= g_glBelow;
    int w = g_client.right, h = g_client.bottom;
    // UE4's SetFullscreenState, refused in windowed mode, shrinks the window to 0x0 (then
    // Windows parks it at -32000,-32000): the picture has no place there, the mode is restored
    if (w <= 0 || h <= 0)
    {
        RECT wr;
        GetWindowRect(g_wnd, &wr);
        if (IsIconic(g_wnd) || wr.left <= -16000 || wr.top <= -16000)
            InterlockedExchange(&g_apply, 1);
        return;
    }
    int stretch = g_mode == WL_MODE_WINDOW_STRETCH || g_mode == WL_MODE_FULLSCREEN_STRETCH || g_mode == WL_MODE_BORDERLESS_STRETCH;
    RECT frame = stretch ? g_client : fit(w, h, frame_aspect());
    RECT pic = frame, shown = frame;
    int kind = view_kind();
    double own = g_bbH > 0 ? (double)g_bbW / g_bbH : 1, frameShape = frame_aspect();
    int fw = frame.right - frame.left, fh = frame.bottom - frame.top;
    if (kind == VIEW_FIT && g_bbH > 0)
    {
        // The picture whole inside the frame at the game's own shape (its render resolution's), its
        // bars as parts of the frame: a 4:3 game in a 16:9 frame gets bars left and right, a 16:9 one
        // in a 4:3 frame above and below. The bars follow the frame when it is stretched (a 4:3
        // screen getting a 16:9 signal).
        if (own > frameShape)
        {
            int ph = (int)floor(fh * frameShape / own + 0.5);
            pic.top = frame.top + (fh - ph) / 2;
            pic.bottom = pic.top + ph;
        }
        else
        {
            int pw = (int)floor(fw * own / frameShape + 0.5);
            pic.left = frame.left + (fw - pw) / 2;
            pic.right = pic.left + pw;
        }
        shown = pic;
    }
    else if ((kind == VIEW_CROP || kind == VIEW_BARREL) && g_bbH > 0)
    {
        // The frame filled; the whole picture at the crop's scale, centred on it, beyond it
        if (own > frameShape)
        {
            int pw = (int)floor(fw * own / frameShape + 0.5);
            pic.left = frame.left - (pw - fw) / 2;
            pic.right = pic.left + pw;
        }
        else
        {
            int ph = (int)floor(fh * frameShape / own + 0.5);
            pic.top = frame.top - (ph - fh) / 2;
            pic.bottom = pic.top + ph;
        }
    }
    g_src = crop_source(g_bbW, g_bbH, wl_menu_is_open()); // the menu whole: the middle while it is open
    if (!EqualRect(&shown, &g_dest))
        InterlockedExchange(&g_repaint, 1);
    g_dest = shown;
    g_pic = pic;
    g_full = EqualRect(&shown, &g_client);
    if (g_child && !EqualRect(&shown, &g_childRect))
    {
        g_childRect = shown;
        wl_log("display: client %dx%d, picture %ldx%ld at %ld,%ld", w, h, shown.right - shown.left, shown.bottom - shown.top, shown.left, shown.top);
        SetWindowPos(g_child, NULL, shown.left, shown.top, shown.right - shown.left, shown.bottom - shown.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | (owns(g_child) ? 0 : SWP_ASYNCWINDOWPOS));
    }
}

// FULLSCREEN: the screen the window is on switched to its smallest mode holding the game's picture
// (CDS_FULLSCREEN: a temporary mode, which Windows also takes back when the game ends), back to the
// desktop's in the other modes. A change the screen refuses is tried once: the full screen then
// stays at the desktop's resolution, as BORDERLESS.
static wchar_t g_screen[CCHDEVICENAME]; // the screen switched, "" when none
static int g_screenRefusedW, g_screenRefusedH;

static void screen_resolution(int full)
{
    if (!full)
    {
        if (!g_screen[0])
            return;
        wl_busy_enter();
        LONG r = ChangeDisplaySettingsExW(g_screen, NULL, NULL, 0, NULL);
        wl_busy_leave();
        wl_log("display: the screen back at the desktop's resolution (%ld)", r);
        g_screen[0] = 0;
        return;
    }
    if (g_screen[0] || g_bbW <= 0 || g_bbH <= 0 || (g_bbW == g_screenRefusedW && g_bbH == g_screenRefusedH))
        return;
    MONITORINFOEXW mi;
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(chosen_monitor(), &mi))
        return;
    // The screen's smallest mode holding the picture (its own size when the screen has it), as SDL
    // chooses for linuxloader
    DEVMODEW dm = {}, m = {};
    dm.dmSize = m.dmSize = sizeof dm;
    DWORD bestArea = 0;
    for (DWORD i = 0; EnumDisplaySettingsW(mi.szDevice, i, &m); i++)
        if (m.dmPelsWidth >= (DWORD)g_bbW && m.dmPelsHeight >= (DWORD)g_bbH && (!bestArea || m.dmPelsWidth * m.dmPelsHeight < bestArea))
        {
            bestArea = m.dmPelsWidth * m.dmPelsHeight;
            dm.dmPelsWidth = m.dmPelsWidth;
            dm.dmPelsHeight = m.dmPelsHeight;
        }
    if (!bestArea)
    {
        dm.dmPelsWidth = (DWORD)g_bbW;
        dm.dmPelsHeight = (DWORD)g_bbH;
    }
    dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
    wl_busy_enter();
    LONG r = ChangeDisplaySettingsExW(mi.szDevice, &dm, NULL, CDS_FULLSCREEN, NULL);
    wl_busy_leave();
    if (r == DISP_CHANGE_SUCCESSFUL)
    {
        wcscpy_s(g_screen, CCHDEVICENAME, mi.szDevice);
        wl_log("display: the screen at %lux%lu for the full screen (the picture %dx%d)", dm.dmPelsWidth, dm.dmPelsHeight, g_bbW, g_bbH);
    }
    else
    {
        g_screenRefusedW = g_bbW;
        g_screenRefusedH = g_bbH;
        wl_log("display: the screen does not take %dx%d (%ld): full screen at the desktop's resolution", g_bbW, g_bbH, r);
    }
}

// Whether the window that covers the screen is topmost now: while the game starts and with KEEP_FRONT,
// always; else as long as the game has the front (or Windows' screen capture took it). The player gone
// to another program (Alt+Tab), it is given up: that program's window would stay under the game's, the
// keys gone to a window nobody sees (place_step, display_wndproc)
static ULONGLONG g_focusUntil, g_focusNext;
static int focus_is_ours(void);
static int capture_tool(HWND fg);
static int topmost_wanted(void)
{
    return g_keepFront || GetTickCount64() < g_focusUntil || focus_is_ours() || capture_tool(GetForegroundWindow());
}

static void apply_mode(void)
{
    if (!g_wnd)
        return;
    int iconic = IsIconic(g_wnd);
    if (iconic || !IsWindowVisible(g_wnd))
        ShowWindowAsync(g_wnd, SW_RESTORE);
    int mode = g_mode;
    screen_resolution(mode == WL_MODE_FULLSCREEN || mode == WL_MODE_FULLSCREEN_STRETCH);
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(chosen_monitor(), &mi);
    DWORD ex = (DWORD)GetWindowLongW(g_wnd, GWL_EXSTYLE) & ~(WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_DLGMODALFRAME);
    int cover = mode == WL_MODE_FULLSCREEN || mode == WL_MODE_FULLSCREEN_STRETCH || mode == WL_MODE_BORDERLESS ||
                mode == WL_MODE_BORDERLESS_STRETCH;
    int top = cover && topmost_wanted();
    if (top)
        ex |= WS_EX_TOPMOST;
    else
        ex &= ~WS_EX_TOPMOST;
    int x, y, w, h;
    DWORD style;
    int full = mode == WL_MODE_FULLSCREEN || mode == WL_MODE_FULLSCREEN_STRETCH || mode == WL_MODE_BORDERLESS || mode == WL_MODE_BORDERLESS_STRETCH;
    HMENU menu = GetMenu(g_wnd);
    if (full && menu)
    {
        g_menu = menu;
        wl_busy_enter();
        SetMenu(g_wnd, NULL);
        wl_busy_leave();
        wl_log("display: the game window's menu bar taken off (%s)", g_modeNames[mode]);
    }
    else if (!full && !menu && g_menu)
    {
        wl_busy_enter();
        SetMenu(g_wnd, g_menu);
        wl_busy_leave();
        wl_log("display: the game window's menu bar given back (%s)", g_modeNames[mode]);
    }

    if (full)
    {
        style = WS_POPUP | WS_VISIBLE | (g_child ? WS_CLIPCHILDREN : 0);
        x = mi.rcMonitor.left;
        y = mi.rcMonitor.top;
        w = mi.rcMonitor.right - mi.rcMonitor.left;
        h = mi.rcMonitor.bottom - mi.rcMonitor.top;
        // An OpenGL window exactly the screen's size is shown by the driver (NVIDIA's) without the
        // desktop's composition: Windows' screenshot (Print Screen, Win+Shift+S) then gets what
        // was under it, or an older picture. One row taller, below the screen, it stays composed
        // (GL_COMPOSED, off by default: the composition may delay the picture)
        g_glBelow = g_glPicture && g_glComposed ? 1 : 0;
        h += g_glBelow;
    }
    else
    {
        g_glBelow = 0;
        style = mode == WL_MODE_WINDOW_STRETCH ? WS_OVERLAPPEDWINDOW | WS_VISIBLE : WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE;
        style |= g_child ? WS_CLIPCHILDREN : 0;
        RECT frame = {0, 0, 0, 0};
        AdjustWindowRectEx(&frame, style, GetMenu(g_wnd) != NULL, ex);
        int frameW = frame.right - frame.left, frameH = frame.bottom - frame.top;
        const RECT &work = mi.rcWork;

        // A stretched window keeps the size it was given; otherwise the client area takes the
        // picture's size at the aspect ratio (widened or heightened), shrunk to fit the screen
        RECT cur;
        GetClientRect(g_wnd, &cur);
        int cw, ch;
        if (mode == WL_MODE_WINDOW_STRETCH && g_appliedMode == WL_MODE_WINDOW_STRETCH && cur.right > 0)
        {
            cw = cur.right;
            ch = cur.bottom;
        }
        else
        {
            double a = frame_aspect();
            cw = g_bbW;
            ch = g_bbH;
            if ((double)cw / ch < a)
                cw = (int)floor(ch * a + 0.5);
            else
                ch = (int)floor(cw / a + 0.5);
            int maxW = work.right - work.left - frameW, maxH = work.bottom - work.top - frameH;
            if (cw > maxW)
            {
                ch = MulDiv(ch, maxW, cw);
                cw = maxW;
            }
            if (ch > maxH)
            {
                cw = MulDiv(cw, maxH, ch);
                ch = maxH;
            }
        }
        w = cw + frameW;
        h = ch + frameH;
        x = work.left + (work.right - work.left - w) / 2;
        y = work.top + (work.bottom - work.top - h) / 2;
    }

    SetRect(&g_keptRect, x, y, x + w, y + h);
    InterlockedExchange(&g_keepWindow, full);
    RECT wr;
    GetWindowRect(g_wnd, &wr);
    DWORD curStyle = (DWORD)GetWindowLongW(g_wnd, GWL_STYLE);
    // Topmost only by SetWindowPos (the style's bit alone does not move the window): a window already
    // shown kept its place under the others, which then came over the full screen when they took the
    // focus (Initial D 8: a chat program, a browser, a console; its picture still on the screen, the driver
    // showing it unscathed, the keys gone to them)
    int topmost = (GetWindowLongW(g_wnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    int already = !iconic && IsWindowVisible(g_wnd) && curStyle == style && wr.left == x && wr.top == y && wr.right == x + w &&
                  wr.bottom == y + h && topmost == top;
    if (already)
    {
        g_appliedMode = mode;
        layout();
        return;
    }

    wl_busy_enter();
    SetWindowLongW(g_wnd, GWL_STYLE, (LONG)style);
    SetWindowLongW(g_wnd, GWL_EXSTYLE, (LONG)ex);
    // SWP_NOACTIVATE + HWND_NOTOPMOST on an already visible window sends it behind the caller
    // (UE4 retries exclusive fullscreen, the picture jumps in front then back): resized in place
    // (a topmost one, back in a window, leaves the topmost ones: over the others)
    UINT flags = SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOACTIVATE;
    HWND after = top ? HWND_TOPMOST : HWND_TOP;
    if (iconic || !IsWindowVisible(g_wnd))
        flags = SWP_FRAMECHANGED | SWP_SHOWWINDOW;
    else if (top && !topmost)
        flags &= ~SWP_NOZORDER;
    else if (!top && topmost)
    {
        flags &= ~SWP_NOZORDER;
        after = HWND_NOTOPMOST;
    }
    SetWindowPos(g_wnd, after, x, y, w, h, flags);
    wl_busy_leave();
    g_appliedMode = mode;
    layout();
    InterlockedExchange(&g_repaint, 1);
    wl_log("display: %s %s, window %dx%d at %d,%d, picture %ldx%ld at %ld,%ld%s", g_modeNames[mode], g_aspectNames[g_aspect], w, h, x, y,
           g_dest.right - g_dest.left, g_dest.bottom - g_dest.top, g_dest.left, g_dest.top,
           placed() || g_glPicture || g_full ? "" : " (the picture fills the window: it is not placed)");
}

static void paint_bars(void)
{
    HDC dc = GetDC(g_wnd);
    if (!dc)
        return;
    HBRUSH black = (HBRUSH)GetStockObject(BLACK_BRUSH);
    RECT r;
    SetRect(&r, 0, 0, g_client.right, g_dest.top);
    FillRect(dc, &r, black);
    SetRect(&r, 0, g_dest.bottom, g_client.right, g_client.bottom);
    FillRect(dc, &r, black);
    SetRect(&r, 0, g_dest.top, g_dest.left, g_dest.bottom);
    FillRect(dc, &r, black);
    SetRect(&r, g_dest.right, g_dest.top, g_client.right, g_dest.bottom);
    FillRect(dc, &r, black);
    ReleaseDC(g_wnd, dc);
}

// ------------------------------------------------------------------------------
// The keyboard's focus: the game's window brought to the front as it starts
// ------------------------------------------------------------------------------

// Windows lets a program put its window in front only in some cases (started by the program in
// front, or the last one to get input), which a game started through the launcher, and the picker
// before it, may no longer meet once its window shows: GTI Club 3's stays behind, its keys unread
// (the keyboard counts only with the focus, controls.cpp). For the window's first seconds it is
// put back in front whenever it is not; after them, a window the player put behind stays there.
// Not in agent mode: its inputs are not the keyboard's, and a test must not take the desktop.
#define FOCUS_MS 10000
static void front_window(char *out, size_t n);
static void describe_window(HWND wnd, char *out, size_t n);

// HIDE_CURSOR: no pointer over the picture in the full screen and borderless modes, the menu closed
static int cursor_hidden(void)
{
    int mode = g_appliedMode;
    return g_hideCursor && !wl_menu_is_open() &&
           (mode == WL_MODE_FULLSCREEN || mode == WL_MODE_FULLSCREEN_STRETCH || mode == WL_MODE_BORDERLESS || mode == WL_MODE_BORDERLESS_STRETCH);
}

static UINT g_focusMsg;
static int focus_is_ours(void)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

// Another program's window over the game's, the whole of it or a part. The focus does not tell: a
// window may have it and stay under another. The topmost ones are left alone (an overlay, the
// taskbar), and those Windows does not draw (cloaked)
static HWND window_over(HWND wnd, int whole)
{
    RECT mine, r, both;
    if (!IsWindowVisible(wnd) || IsIconic(wnd) || !GetWindowRect(wnd, &mine))
        return NULL;
    int n = 0;
    for (HWND w = GetWindow(wnd, GW_HWNDPREV); w && n < 500; w = GetWindow(w, GW_HWNDPREV), n++)
    {
        DWORD pid = 0, cloaked = 0;
        if (!IsWindowVisible(w) || IsIconic(w) || (GetWindowLongW(w, GWL_EXSTYLE) & (WS_EX_TOPMOST | WS_EX_TRANSPARENT)))
            continue;
        GetWindowThreadProcessId(w, &pid);
        if (pid == GetCurrentProcessId() || !GetWindowRect(w, &r) || !IntersectRect(&both, &mine, &r) || (whole && !EqualRect(&both, &mine)))
            continue;
        if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked)
            continue;
        return w;
    }
    return NULL;
}

// The window in front, another program's, one the player cannot see: not shown (hidden, shrunk, not
// drawn), or all of it under the game's window. A full screen or borderless window is topmost: a
// program that takes the focus (a chat program, a browser, a console another program starts) may stay
// under it, the game's picture on the screen and the keys going to that program, until the game's
// window is clicked. No window in front (a switch going on, the secure desktop): not this
static int front_hidden(HWND fg)
{
    if (!fg || !g_wnd)
        return 0;
    DWORD cloaked = 0;
    if (!IsWindowVisible(fg) || IsIconic(fg) || (SUCCEEDED(DwmGetWindowAttribute(fg, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked))
        return 1;
    RECT mine, r, screens, both;
    if (!GetWindowRect(g_wnd, &mine) || !GetWindowRect(fg, &r))
        return 0;
    SetRect(&screens, GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
            GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN),
            GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN));
    if (!IntersectRect(&r, &r, &screens))
        return 1; // off the screens
    if (!IntersectRect(&both, &mine, &r) || !EqualRect(&both, &r))
        return 0; // a part of it beside the game's window
    int n = 0;
    for (HWND w = GetWindow(g_wnd, GW_HWNDNEXT); w && n < 2000; w = GetWindow(w, GW_HWNDNEXT), n++)
        if (w == fg)
            return 1;
    return 0; // over the game's window
}

// Windows' screen capture (Print Screen, Win+Shift+S: the Snipping Tool's overlay, hidden for a
// moment as it opens): left in front while the player chooses the part to capture
static int capture_tool(HWND fg)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    HANDLE p = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : NULL;
    if (!p)
        return 0;
    wchar_t exe[MAX_PATH];
    DWORD len = MAX_PATH;
    int is = 0;
    if (QueryFullProcessImageNameW(p, 0, exe, &len))
    {
        const wchar_t *name = wcsrchr(exe, L'\\');
        name = name ? name + 1 : exe;
        is = !_wcsicmp(name, L"SnippingTool.exe") || !_wcsicmp(name, L"ScreenClippingHost.exe") || !_wcsicmp(name, L"ScreenSketch.exe");
    }
    CloseHandle(p);
    return is;
}

// Without KEEP_FRONT, past the start: the full screen window's place when the game loses the front (no
// longer topmost, under the window that took it, which Windows may have raised before that) and when it
// has it again (topmost). On the window's own thread
static void place_window(HWND wnd)
{
    if (wnd != g_wnd || !g_keepWindow || g_keepFront || GetTickCount64() < g_focusUntil || !IsWindowVisible(wnd) || IsIconic(wnd))
        return;
    int topmost = (GetWindowLongW(wnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    HWND fg = GetForegroundWindow(), after;
    if (fg == wnd)
    {
        if (topmost)
            return;
        after = HWND_TOPMOST;
    }
    else
    {
        if (focus_is_ours() || capture_tool(fg))
            return; // a window of the game's own, or the capture of its picture
        DWORD cloaked = 0;
        int seen = fg && IsWindowVisible(fg) && !IsIconic(fg) &&
                   !(SUCCEEDED(DwmGetWindowAttribute(fg, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked);
        if (seen && !(GetWindowLongW(fg, GWL_EXSTYLE) & WS_EX_TOPMOST) && front_hidden(fg))
            after = fg; // behind a window that is not topmost: no longer topmost either
        else if (topmost)
            after = HWND_NOTOPMOST;
        else
            return;
    }
    wl_busy_enter();
    SetWindowPos(wnd, after, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    wl_busy_leave();
    static int told;
    if (told++ < 20)
    {
        char what[160];
        describe_window(fg, what, sizeof what);
        if (after == HWND_TOPMOST)
            wl_log("display: the game has the front again: its window over the others");
        else
            wl_log("display: the front gone to another program (%s): the game's window no longer kept over the others", what);
    }
}

// Put over the window that hides it, on its own thread. Windows does it with the activation, but
// display_wndproc keeps the window's place: D1GP and Dirty Drivin' hide their window to go full
// screen, the front end comes up, and they would get the focus back under it
static void raise_window(HWND wnd, int whole)
{
    HWND over = GetForegroundWindow() == wnd ? window_over(wnd, whole) : NULL;
    if (!over)
        return;
    wl_busy_enter();
    SetWindowPos(wnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    wl_busy_leave();
    static int told;
    if (told++ < 5)
    {
        char what[160];
        describe_window(over, what, sizeof what);
        wl_log("display: the game's window had the focus under another (%s): %s", what, window_over(wnd, whole) ? "it stays there" : "raised");
    }
}

// On the window's own thread (SetForegroundWindow activates it there)
static void take_focus(HWND wnd)
{
    static int told;
    if (focus_is_ours())
        return;
    if (IsIconic(wnd))
        ShowWindow(wnd, SW_RESTORE);
    BringWindowToTop(wnd);
    // Allowed when the launcher passed its right on (AllowSetForegroundWindow); else attached to the
    // input of the window in front, the thread may take its place
    const char *how = "allowed";
    if (!SetForegroundWindow(wnd) || !focus_is_ours())
    {
        HWND fg = GetForegroundWindow();
        DWORD fgThread = fg ? GetWindowThreadProcessId(fg, NULL) : 0, me = GetCurrentThreadId();
        if (fgThread && fgThread != me && AttachThreadInput(me, fgThread, TRUE))
        {
            BringWindowToTop(wnd);
            SetForegroundWindow(wnd);
            AttachThreadInput(me, fgThread, FALSE);
            how = "input attached";
        }
    }
    // Last, the way Alt+Tab switches (a program started from afar, a scheduled task: the two above
    // are refused while the front end is in front)
    if (!focus_is_ours())
    {
        SwitchToThisWindow(wnd, TRUE);
        how = "switched to";
    }
    if (focus_is_ours() && cursor_hidden())
        SetCursor(NULL);
    if (focus_is_ours() && told < 3)
    {
        told++;
        wl_log("display: the game's window %p put in front (%s)", wnd, how);
    }
}

static int agent_mode(void)
{
    wchar_t agent[8];
    return GetEnvironmentVariableW(WL_ENV_AGENT, agent, 8) && agent[0] == L'1';
}

// Direct3D 9 refuses a windowed device while another program shows a full screen window in front (a
// front end): D3DERR_NOTAVAILABLE in agent mode, which leaves the game's window behind (focus_start);
// D3DERR_DEVICELOST (lost) when the front end comes back for a moment, the game having hidden its
// window (Dirty Drivin' then takes its small window's size, 680x384, for good). The window (its top
// level one: the device's may be the multisampling child) is put in front, the device asked again by
// the caller. 1: done
int wl_display_refused_front(HWND wnd, int lost)
{
    if ((!lost && !agent_mode()) || !wnd || !IsWindow(wnd))
        return 0;
    HWND top = GetAncestor(wnd, GA_ROOT);
    if (top)
        wnd = top;
    HWND fg = GetForegroundWindow();
    char what[160];
    describe_window(fg, what, sizeof what);
    // From another thread, it would wait for the window's, which may be waiting for the device: only asked again
    const int left = lost && !owns(wnd);
    wl_log("display: the device refused with %s in front: the game's window %p %s (%s)", what, wnd, left ? "left there" : "put in front",
           lost ? "device lost" : "agent mode");
    if (left)
        return 1;
    take_focus(wnd);
    if (!focus_is_ours())
        wl_log("display: the game's window could not be put in front");
    return 1;
}

// The other program leaves its full screen once it has seen it lost the front, on its own thread:
// a while given, the messages sent to this thread's windows handled meanwhile (the posted ones left)
void wl_display_refused_wait(void)
{
    MSG m;
    PeekMessageW(&m, NULL, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
    Sleep(100);
}

static void focus_start(void)
{
    if (agent_mode())
        return;
    g_focusMsg = RegisterWindowMessageW(L"windowsloader take focus");
    g_focusUntil = GetTickCount64() + FOCUS_MS;
    g_focusNext = 0;
}

// Each frame: every half second, the window put back in front if another one took it: at the start;
// with KEEP_FRONT, for the whole game, at once when that window is one the player cannot see
// (front_hidden), else once it has kept the front 3 seconds. Without KEEP_FRONT, past the start, the
// player's own switch to another program (Alt+Tab) is left alone
static ULONGLONG g_placeNext; // place_window's next look, once the start is past (0: not yet, or agent mode)

static void focus_step(void)
{
    if (!g_wnd)
        return;
    ULONGLONG now = GetTickCount64();
    // The window's messages tell the front lost, but Windows may raise the other one before or after
    // them (and the Alt+Tab list takes the front first): looked at again, 4 times a second
    if (g_placeNext && now >= g_placeNext)
    {
        g_placeNext = now + 250;
        if (owns(g_wnd))
            place_window(g_wnd);
        else
            PostMessageW(g_wnd, g_focusMsg, 2, 0);
    }
    if (!g_focusUntil)
        return;
    static ULONGLONG lostSince;
    static int hiddenSeen;
    int start = now < g_focusUntil;
    if (!start && !g_keepFront)
    {
        g_focusUntil = 0;
        g_placeNext = 1;
        if (!focus_is_ours())
            wl_log("display: the game's window is not in front (another program kept it): its keys are read once it is clicked, ExitGame's "
                   "until then");
        return;
    }
    if (focus_is_ours())
    {
        lostSince = 0;
        hiddenSeen = 0;
        if (now < g_focusNext)
            return;
        g_focusNext = now + 500;
        if (GetForegroundWindow() != g_wnd || !window_over(g_wnd, 1))
            return;
        if (owns(g_wnd))
            raise_window(g_wnd, 1);
        else
            PostMessageW(g_wnd, g_focusMsg, 1, 0);
        return;
    }
    if (now < g_focusNext)
        return;
    g_focusNext = now + 500;
    if (!start)
    {
        HWND fg = GetForegroundWindow();
        if (capture_tool(fg))
        {
            lostSince = 0;
            hiddenSeen = 0;
            return;
        }
        // A window the player cannot see: back in front at once (seen twice, half a second apart: a
        // window opening may be hidden for a moment)
        if (front_hidden(fg))
        {
            if (!hiddenSeen++)
                return;
            static int told;
            if (told++ < 20)
            {
                char what[160];
                describe_window(fg, what, sizeof what);
                wl_log("display: the window in front (%s) cannot be seen, under the game's: the game's put back in front", what);
            }
            lostSince = 0;
            hiddenSeen = 0;
        }
        else
        {
            hiddenSeen = 0;
            // KEEP_FRONT: put back in front once another window has kept it 3 seconds
            if (!lostSince)
                lostSince = now;
            if (now - lostSince < 3000)
                return;
            static int told;
            if (told++ < 20)
            {
                char what[160];
                front_window(what, sizeof what);
                wl_log("display: KEEP_FRONT: the game's window put back in front (%s had it)", what);
            }
            lostSince = now;
        }
    }
    if (owns(g_wnd))
        take_focus(g_wnd);
    else
        PostMessageW(g_wnd, g_focusMsg, 0, 0);
}

// ------------------------------------------------------------------------------
// The window procedure: the settings menu's input, Alt+Enter, repainting the bars
// ------------------------------------------------------------------------------

// A window, for the log: its program and class
static void describe_window(HWND fg, char *out, size_t n)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    char cls[64] = "";
    if (fg)
        GetClassNameA(fg, cls, sizeof cls);
    char exe[MAX_PATH] = "?";
    HANDLE p = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : NULL;
    if (p)
    {
        DWORD len = sizeof exe;
        if (QueryFullProcessImageNameA(p, 0, exe, &len))
        {
            const char *slash = strrchr(exe, '\\');
            if (slash)
                memmove(exe, slash + 1, strlen(slash + 1) + 1);
        }
        CloseHandle(p);
    }
    _snprintf_s(out, n, _TRUNCATE, "%p, %s, class '%s'%s", (void *)fg, exe, cls, pid == GetCurrentProcessId() ? ", the game's" : "");
}

static void front_window(char *out, size_t n)
{
    describe_window(GetForegroundWindow(), out, n);
}

// What ends or puts aside the game's window, logged: a DXUT game (Battle Gear 4 Pro and Tuned) saves
// its settings, hides its window and quits on a stray Escape, which looks like a crash at its start.
// The closes are logged by display_wndproc itself, which keeps them from here
static void log_window_event(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    const char *what = NULL;
    char extra[48] = "";
    switch (msg)
    {
    case WM_CLOSE: what = "WM_CLOSE"; break;
    case WM_DESTROY: what = "WM_DESTROY"; break;
    case WM_ENDSESSION: what = "WM_ENDSESSION"; break;
    case WM_ACTIVATEAPP: what = wp ? "WM_ACTIVATEAPP (active)" : "WM_ACTIVATEAPP (inactive)"; break;
    case WM_SHOWWINDOW: what = wp ? NULL : "WM_SHOWWINDOW (hidden)"; break;
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_CLOSE || (wp & 0xFFF0) == SC_MINIMIZE)
            what = (wp & 0xFFF0) == SC_CLOSE ? "WM_SYSCOMMAND SC_CLOSE" : "WM_SYSCOMMAND SC_MINIMIZE";
        break;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (wp == VK_ESCAPE || wp == VK_F4)
        {
            what = msg == WM_KEYDOWN ? "WM_KEYDOWN" : "WM_SYSKEYDOWN";
            _snprintf_s(extra, sizeof extra, _TRUNCATE, " %s%s", wp == VK_ESCAPE ? "Escape" : "F4", (lp & (1 << 30)) ? " (repeat)" : "");
        }
        break;
    }
    if (!what)
        return;
    static volatile LONG logged;
    if (InterlockedIncrement(&logged) > 40)
        return;
    char front[MAX_PATH + 96];
    front_window(front, sizeof front);
    wl_log("display: window %p: %s%s, in front %s", (void *)h, what, extra, front);
}

// The procedure display_wndproc replaced in this window; NULL when windowsloader has not taken it
static WNDPROC original_proc(HWND h, int *unicode)
{
    WNDPROC proc = NULL;
    AcquireSRWLockShared(&g_procsLock);
    for (int i = 0; i < (int)(sizeof g_procs / sizeof g_procs[0]); i++)
        if (g_procs[i].wnd == h)
        {
            proc = g_procs[i].proc;
            if (unicode)
                *unicode = g_procs[i].unicode;
            break;
        }
    ReleaseSRWLockShared(&g_procsLock);
    return proc;
}

static void forget_proc(HWND h)
{
    AcquireSRWLockExclusive(&g_procsLock);
    for (int i = 0; i < (int)(sizeof g_procs / sizeof g_procs[0]); i++)
        if (g_procs[i].wnd == h)
        {
            g_procs[i].wnd = NULL;
            g_procs[i].proc = NULL;
        }
    ReleaseSRWLockExclusive(&g_procsLock);
}

static LRESULT call_original(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    int unicode = 0;
    WNDPROC proc = original_proc(h, &unicode);
    if (!proc)
        return IsWindowUnicode(h) ? DefWindowProcW(h, msg, wp, lp) : DefWindowProcA(h, msg, wp, lp);
    LRESULT r = unicode ? CallWindowProcW(proc, h, msg, wp, lp) : CallWindowProcA(proc, h, msg, wp, lp);
    if (msg == WM_NCDESTROY)
        forget_proc(h); // its handle may be another window's later
    return r;
}

static LRESULT CALLBACK display_wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp);

// The window's procedure taken (display_wndproc), once per window
static int take_proc(HWND wnd)
{
    if (original_proc(wnd, NULL))
        return 1;
    int unicode = IsWindowUnicode(wnd);
    WNDPROC cur = (WNDPROC)(unicode ? GetWindowLongPtrW(wnd, GWLP_WNDPROC) : GetWindowLongPtrA(wnd, GWLP_WNDPROC));
    int slot = -1;
    AcquireSRWLockExclusive(&g_procsLock);
    for (int i = 0; i < (int)(sizeof g_procs / sizeof g_procs[0]) && slot < 0; i++)
        if (!g_procs[i].wnd)
        {
            slot = i;
            g_procs[i].proc = cur; // kept before the window's first message to display_wndproc
            g_procs[i].unicode = unicode;
            g_procs[i].wnd = wnd;
        }
    ReleaseSRWLockExclusive(&g_procsLock);
    if (slot < 0)
    {
        wl_log("display: window %p's procedure not taken (too many windows)", wnd);
        return 0;
    }
    WNDPROC was = (WNDPROC)(unicode ? SetWindowLongPtrW(wnd, GWLP_WNDPROC, (LONG_PTR)display_wndproc)
                                    : SetWindowLongPtrA(wnd, GWLP_WNDPROC, (LONG_PTR)display_wndproc));
    if (!was)
    {
        forget_proc(wnd);
        wl_log("display: window %p's procedure not taken (error %lu)", wnd, GetLastError());
        return 0;
    }
    if (was != cur)
    {
        AcquireSRWLockExclusive(&g_procsLock);
        g_procs[slot].proc = was; // changed meanwhile
        ReleaseSRWLockExclusive(&g_procsLock);
    }
    return 1;
}

// A game that ignores the close of the window it draws in (Ford Racing: its window kept, the race on;
// Crazy Speed: its window closed, the game and its sound on) ends 1.5 s later, as by ExitGame. Never
// started: display_wndproc answers Alt+F4 (a cabinet's exit, BackForceFeeder's "Exit" sends it),
// WM_CLOSE (a front end's exit) and SC_CLOSE before
static DWORD WINAPI close_watch(LPVOID what)
{
    Sleep(1500);
    if (wl_menu_is_open())
        return 0;
    wl_log("display: %s: the game still runs 1.5 s later: it ends", (const char *)what);
    TerminateProcess(GetCurrentProcess(), 0);
    return 0;
}

static void close_watch_start(const char *what)
{
    static volatile LONG started;
    HANDLE t;
    if (!InterlockedExchange(&started, 1) && (t = CreateThread(NULL, 0, close_watch, (LPVOID)what, 0, NULL)) != NULL)
        CloseHandle(t);
}

static LRESULT CALLBACK display_wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    // Alt+F4 quits. Any other close asked of the window (WM_CLOSE, the window menu's Close,
    // something sent while the player went back to Windows) is noted and left out: it would quit
    // the game in the middle of a race
    if (msg == WM_SYSKEYDOWN && wp == VK_F4 && (lp & (1 << 29)))
    {
        wl_log("display: Alt+F4, quit");
        TerminateProcess(GetCurrentProcess(), 0);
        return 0;
    }
    if (msg == WM_CLOSE || (msg == WM_SYSCOMMAND && (wp & 0xFFF0) == SC_CLOSE))
    {
        int altF4 = (GetAsyncKeyState(VK_MENU) & 0x8000) && (GetAsyncKeyState(VK_F4) & 0x8000);
        wl_log("display: %s%s", msg == WM_CLOSE ? "WM_CLOSE" : "SC_CLOSE", altF4 ? " with Alt+F4 held, quit" : " left out (not Alt+F4)");
        if (altF4)
            TerminateProcess(GetCurrentProcess(), 0);
        return 0;
    }
    LRESULT result;
    log_window_event(h, msg, wp, lp);
    if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && !(lp & (1 << 30)))
        wl_controls_key_pressed((int)wp);
    if (msg == WM_SYSKEYDOWN && wp == VK_F4 && (lp & (1 << 29)) && !(lp & (1 << 30)) && !wl_menu_is_open())
        close_watch_start("Alt+F4");
    else if ((msg == WM_CLOSE || (msg == WM_SYSCOMMAND && (wp & 0xFFF0) == SC_CLOSE)) && h == g_wnd && !wl_menu_is_open())
        close_watch_start(msg == WM_CLOSE ? "WM_CLOSE" : "SC_CLOSE");
    // A game that pauses when its window loses the activation (Sega Rally 3: its threads stopped, a
    // race's loading or the race itself frozen while another program's window is in front, until the
    // game's is clicked; Battle Gear 4 too): a cabinet's game runs on, the loss not passed on (KEEP_ACTIVE)
    if (msg == WM_ACTIVATEAPP && !wp)
        place_window(h);
    if (msg == WM_ACTIVATEAPP && !wp && g_keepActive)
    {
        static volatile LONG logged;
        if (InterlockedIncrement(&logged) <= 5)
            wl_log("display: WM_ACTIVATEAPP (inactive) not passed on: the game runs on");
        return 0;
    }
    if (msg == g_focusMsg && g_focusMsg)
    {
        if (wp == 2)
            place_window(h);
        else if (wp) // raised only: the player may have gone to another program since
            raise_window(h, 1);
        else
            take_focus(h);
        return 0;
    }
    // HIDE_CURSOR: over the picture, no pointer (Windows asks at each move); on the frame, Windows's
    if (msg == WM_SETCURSOR && LOWORD(lp) == HTCLIENT && cursor_hidden())
    {
        SetCursor(NULL);
        return TRUE;
    }
    if (msg == WM_ACTIVATE && LOWORD(wp) != WA_INACTIVE && cursor_hidden())
        SetCursor(NULL);
    if (msg == WM_ACTIVATE && LOWORD(wp) != WA_INACTIVE && h == g_wnd)
    {
        place_window(h);
        raise_window(h, 0);
    }
    if (wl_menu_wndproc(h, msg, wp, lp, &result))
        return result;
    if (msg == WM_SYSKEYDOWN && wp == VK_RETURN && (lp & (1 << 29)))
    {
        InterlockedExchange(&g_toggle, 1);
        return 0;
    }
    if (msg == WM_SYSCHAR && wp == VK_RETURN)
        return 0; // no beep for Alt+Enter
    // Alt alone or with a letter opens the window's menu (SC_KEYMENU): Windows then runs its own
    // modal loop in the game's DefWindowProc and the game's thread stops until a key or a click ends
    // it (Daytona in a framed window: many seconds without a frame, its link to the other cabinet
    // lost). Not for a game's window; the window's moves and sizes are logged, they stop it too
    if (msg == WM_SYSCOMMAND && (wp & 0xFFF0) == SC_KEYMENU)
    {
        static volatile LONG logged;
        if (InterlockedIncrement(&logged) <= 10)
            wl_log("display: the window's menu (Alt, key 0x%Ix) not opened: it would stop the game", lp);
        return 0;
    }
    if (msg == WM_ENTERMENULOOP || msg == WM_EXITMENULOOP || msg == WM_ENTERSIZEMOVE || msg == WM_EXITSIZEMOVE)
    {
        static volatile LONG logged;
        if (InterlockedIncrement(&logged) <= 50)
            wl_log("display: %s (the game stops meanwhile)", msg == WM_ENTERMENULOOP  ? "a menu opened on the window"
                                                           : msg == WM_EXITMENULOOP   ? "the window's menu closed"
                                                           : msg == WM_ENTERSIZEMOVE ? "the window moved or sized by the mouse or keyboard"
                                                                                      : "the window's move or size ended");
    }
    if (msg == g_applyMsg && g_applyMsg)
    {
        apply_mode();
        return 0;
    }
    // UE4 reacts to a refused DXGI exclusive fullscreen by minimizing / parking the window at
    // -32000,-32000, the picture then occluded: the window stays where apply_mode put it
    if (msg == WM_SYSCOMMAND && (wp & 0xFFF0) == SC_MINIMIZE)
        return 0;
    // Arcade titles treat Alt+Tab as a cabinet fault (SWDC goes to ErrorMode): the window's loss of
    // the front not passed on either
    if (g_keepActive && (msg == WM_KILLFOCUS || (msg == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE)))
        return 0;
    if (msg == WM_WINDOWPOSCHANGING && lp && !wl_busy())
    {
        WINDOWPOS *pos = (WINDOWPOS *)lp;
        // Its place in the pile kept, whatever is asked (the message does not tell up from down):
        // raise_window puts it back on top, and apply_mode when it was hidden
        pos->flags |= SWP_NOZORDER;
        if (pos->flags & SWP_HIDEWINDOW)
            pos->flags &= ~SWP_HIDEWINDOW;
        if (!(pos->flags & SWP_NOMOVE) && (pos->x <= -16000 || pos->y <= -16000))
            pos->flags |= SWP_NOMOVE | SWP_NOSIZE;
    }
    if (msg == WM_PAINT || msg == WM_SIZE || msg == WM_ERASEBKGND)
        InterlockedExchange(&g_repaint, 1);
    // Full screen and borderless: the window stays where windowsloader put it, the whole screen,
    // whatever the game does to it after (on a 1024x768 screen: D1GP shrinks it to the work area
    // above the taskbar, SWDC to its 853x640, Crazy Ride takes its framed window back, Initial D Zero
    // asks 1040x754, larger than the screen). Minimized, it is left alone
    if (g_keepWindow && h == g_wnd && msg == WM_WINDOWPOSCHANGING && lp && !IsIconic(h))
    {
        WINDOWPOS *p = (WINDOWPOS *)lp;
        int changed = 0;
        if (!(p->flags & SWP_NOMOVE) && (p->x != g_keptRect.left || p->y != g_keptRect.top))
        {
            p->x = g_keptRect.left;
            p->y = g_keptRect.top;
            changed = 1;
        }
        int w = g_keptRect.right - g_keptRect.left, hh = g_keptRect.bottom - g_keptRect.top;
        if (!(p->flags & SWP_NOSIZE) && (p->cx != w || p->cy != hh))
        {
            p->cx = w;
            p->cy = hh;
            changed = 1;
        }
        static volatile LONG told;
        if (changed && InterlockedIncrement(&told) <= 5)
            wl_log("display: the game moved or sized its window: kept at %ldx%ld at %ld,%ld (%s)", (long)w, (long)hh, g_keptRect.left, g_keptRect.top,
                   g_modeNames[g_appliedMode]);
    }
    if (g_keepWindow && h == g_wnd && msg == WM_STYLECHANGING && lp)
    {
        STYLESTRUCT *s = (STYLESTRUCT *)lp;
        const DWORD frame = WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_CHILD;
        const DWORD exFrame = WS_EX_TOPMOST | WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_DLGMODALFRAME | WS_EX_STATICEDGE;
        DWORD want = wp == (WPARAM)GWL_STYLE ? (s->styleNew & ~frame) | WS_POPUP : s->styleNew & ~exFrame;
        static volatile LONG told;
        if (want != s->styleNew && InterlockedIncrement(&told) <= 5)
            wl_log("display: the game changed its window's %s (0x%08lx): its frame left out (%s)", wp == (WPARAM)GWL_STYLE ? "style" : "extended style",
                   s->styleNew, g_modeNames[g_appliedMode]);
        s->styleNew = want;
    }
    // The window's size is windowsloader's: a game that limits it (Frenzy Express: 640x480 at most,
    // its cabinet's screen) gets Windows' own limits back
    if (msg == WM_GETMINMAXINFO && lp)
    {
        LRESULT r = call_original(h, msg, wp, lp);
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMaxTrackSize.x = GetSystemMetrics(SM_CXMAXTRACK);
        mm->ptMaxTrackSize.y = GetSystemMetrics(SM_CYMAXTRACK);
        mm->ptMaxSize.x = GetSystemMetrics(SM_CXMAXIMIZED);
        mm->ptMaxSize.y = GetSystemMetrics(SM_CYMAXIMIZED);
        return r;
    }
    // The game sees its window at its picture's size (as by GetClientRect above)
    if (msg == WM_SIZE && h == g_wnd && wp != SIZE_MINIMIZED && g_bbW > 0 && g_bbH > 0)
        lp = MAKELPARAM(g_bbW, g_bbH);
    return call_original(h, msg, wp, lp);
}

// ------------------------------------------------------------------------------
// From the Direct3D 9 hooks
// ------------------------------------------------------------------------------

static int g_noMultisample;

void wl_display_no_multisample(void)
{
    g_noMultisample = 1;
}

static HWND child_window(HWND parent);

void wl_display_prepare(D3DPRESENT_PARAMETERS *pp, HWND focus)
{
    if (!g_wl.windowed || !pp || !pp->Windowed)
        return;
    patch_rect_module();
    // FULLSCREEN: the screen's mode changed before the device is made, not after (its device then
    // lost for good: SuperCars' Present fails at once, thousands of times a second, nothing drawn)
    if ((g_mode == WL_MODE_FULLSCREEN || g_mode == WL_MODE_FULLSCREEN_STRETCH) && !g_screen[0] && pp->BackBufferWidth &&
        pp->BackBufferHeight)
    {
        g_bbW = (int)pp->BackBufferWidth;
        g_bbH = (int)pp->BackBufferHeight;
        screen_resolution(1);
        if (g_screen[0])
        {
            // the change told to the windows (WM_DISPLAYCHANGE) before the device is made
            MSG msg;
            for (int i = 0; i < 20; i++, Sleep(50))
                while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
                {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
        }
    }
    if (g_noMultisample && pp->MultiSampleType != D3DMULTISAMPLE_NONE && !g_gdiSetting)
    {
        wl_log("display: the game's multisampled back buffer (%d) made a plain one, to be placed", (int)pp->MultiSampleType);
        pp->MultiSampleType = D3DMULTISAMPLE_NONE;
        pp->MultiSampleQuality = 0;
    }
    wchar_t swap[16] = L"";
    GetEnvironmentVariableW(L"WINDOWSLOADER_SWAP", swap, 16);
    g_gdi = g_gdiSetting;
    int discard = !_wcsicmp(swap, L"discard");
    // A multisampled back buffer takes no destination rectangle (its swap chain cannot be a COPY
    // one): it is presented into a child window placed where the picture goes, as Direct3D 11's.
    // Once made, that child keeps the picture (a Reset to a plain back buffer too)
    HWND parent = pp->hDeviceWindow ? pp->hDeviceWindow : focus;
    if (!g_gdi && !discard && parent && (pp->MultiSampleType != D3DMULTISAMPLE_NONE || d3d9_child()))
    {
        int had = d3d9_child();
        HWND child = child_window(parent);
        if (child != parent)
        {
            pp->hDeviceWindow = child;
            if (!had)
                wl_log("display: the game's multisampled back buffer (%d) presented in window %p, placed where the picture goes",
                       (int)pp->MultiSampleType, child);
        }
    }
    g_copy = !g_gdi && !discard && pp->MultiSampleType == D3DMULTISAMPLE_NONE && !d3d9_child();
    if (g_copy)
    {
        pp->SwapEffect = D3DSWAPEFFECT_COPY;
        pp->BackBufferCount = 1;
    }
}

void wl_display_device(HWND wnd, const D3DPRESENT_PARAMETERS *pp)
{
    if (pp) // the game's window, not the child its picture is presented in
        wl_display_window(wnd && wnd == g_child ? GetParent(wnd) : wnd, (int)pp->BackBufferWidth, (int)pp->BackBufferHeight);
}

HWND wl_display_present_window(HWND wnd)
{
    return wnd && d3d9_child() && wnd == GetParent(g_child) ? g_child : wnd;
}

// The child window the picture is shown in: the mouse goes through it to the game's window, and
// it is never erased (the swap chain draws all of it)
static LRESULT CALLBACK child_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCHITTEST)
        return HTTRANSPARENT;
    if (msg == WM_ERASEBKGND)
        return 1;
    // Its place is windowsloader's: another size (Batman's: DXGI's, its buffers' 1360x768, the
    // picture then in a corner, not stretched) is put back to the picture's
    if (msg == WM_WINDOWPOSCHANGING && lp && h == g_child)
    {
        WINDOWPOS *p = (WINDOWPOS *)lp;
        RECT r = g_childRect;
        int rw = r.right - r.left, rh = r.bottom - r.top;
        if (rw > 0 && rh > 0)
        {
            int moved = !(p->flags & SWP_NOMOVE) && (p->x != r.left || p->y != r.top);
            int sized = !(p->flags & SWP_NOSIZE) && (p->cx != rw || p->cy != rh);
            if (moved || sized)
            {
                static int logged;
                if (logged++ < 4)
                    wl_log("display: the picture's window asked %dx%d at %d,%d: kept at %dx%d at %ld,%ld", p->cx, p->cy, p->x, p->y, rw, rh, r.left,
                           r.top);
                p->x = r.left;
                p->y = r.top;
                p->cx = rw;
                p->cy = rh;
            }
        }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

HWND wl_display_child(HWND parent)
{
    HWND child = child_window(parent);
    if (child != parent)
        g_childDxgi = 1;
    return child;
}

static HWND child_window(HWND parent)
{
    if (!g_wl.windowed || !parent || g_hidden)
        return parent;
    wchar_t swap[16] = L"";
    GetEnvironmentVariableW(L"WINDOWSLOADER_SWAP", swap, 16);
    if (!_wcsicmp(swap, L"discard"))
        return parent; // the game's own swap chain, on its window
    if (g_child && !IsWindow(g_child)) // destroyed with the game's window: made again in the new one
    {
        g_child = NULL;
        g_childDxgi = 0;
    }
    if (g_child)
        return GetParent(g_child) == parent ? g_child : parent;
    static ATOM cls;
    if (!cls)
    {
        WNDCLASSW wc;
        memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = child_proc;
        wc.hInstance = g_wlModule;
        wc.lpszClassName = L"windowsloader picture";
        cls = RegisterClassW(&wc);
    }
    RECT r;
    GetClientRect(parent, &r);
    wl_busy_enter();
    // Hidden when windowsloader copies the picture itself (GDI): the swap chain presents into it,
    // the picture is drawn into the game's window
    g_gdi = g_gdiSetting;
    g_child = CreateWindowExW(0, L"windowsloader picture", L"", WS_CHILD | (g_gdi ? 0 : WS_VISIBLE) | WS_CLIPSIBLINGS, 0, 0, r.right, r.bottom,
                              parent, NULL, g_wlModule, NULL);
    if (g_child)
        SetWindowLongW(parent, GWL_STYLE, GetWindowLongW(parent, GWL_STYLE) | WS_CLIPCHILDREN);
    wl_busy_leave();
    if (!g_child)
    {
        wl_log("display: no child window (error %lu): the picture fills the window", GetLastError());
        return parent;
    }
    g_childRect = r;
    wl_log("display: the swap chain shows the picture in window %p, a child of the game's %p placed where the picture goes", g_child, parent);
    return g_child;
}

void wl_display_hidden(void)
{
    g_hidden = 1;
}

void wl_display_window(HWND wnd, int width, int height)
{
    if (!g_wl.windowed || !wnd)
        return;
    if (g_hidden)
    {
        ShowWindowAsync(wnd, SW_HIDE); // from the render thread: the window's own may be busy
        wl_log("display: window %p hidden (a program of the cabinet's that shows nothing)", wnd);
        return;
    }
    // Only a window of the game's own: never the desktop or another program's
    DWORD pid = 0;
    GetWindowThreadProcessId(wnd, &pid);
    if (wnd == GetDesktopWindow() || pid != GetCurrentProcessId())
    {
        wl_log("display: window %p is not the game's (pid %lu): left alone", wnd, pid);
        return;
    }
    g_wnd = wnd;
    g_bbW = width;
    g_bbH = height;
    if (width > 0 && height > 0)
        wl_log("display: the game's picture is %dx%d, its own shape %.3f (%s)", width, height, (double)width / height,
               fabs((double)width / height - 4.0 / 3.0) < 0.02 ? "4:3" : fabs((double)width / height - 16.0 / 9.0) < 0.02 ? "16:9" : "other");
    if (g_bbW <= 0 || g_bbH <= 0)
    {
        RECT r;
        GetClientRect(wnd, &r);
        g_bbW = r.right;
        g_bbH = r.bottom;
    }
    if (!original_proc(wnd, NULL))
    {
        static int started;
        if (!started)
            g_applyMsg = RegisterWindowMessageW(L"windowsloader apply display mode");
        if (take_proc(wnd) && started)
            wl_log("display: window %p's procedure taken too (the game's picture now in it)", wnd);
        if (!started++)
            focus_start();
    }
    apply_mode();
    focus_step();
}

void wl_display_gl_window(HWND wnd, int width, int height)
{
    g_glPicture = 1;
    wl_display_window(wnd, width, height);
}

// A title given to another thread's window waits for that thread, which may itself be waiting for the
// picture (Unity's main thread, Need for Speed Heat Takedown): each would hold the other, the frame
// late by the whole timeout, once a second. A thread of its own waits instead of the presenting one.
#define TITLE_SIZE 320
static struct
{
    SRWLOCK lock;
    HANDLE ready;
    HWND wnd;
    wchar_t text[TITLE_SIZE];
} g_title = {SRWLOCK_INIT, NULL, NULL, L""};

static DWORD WINAPI title_thread(LPVOID)
{
    for (;;)
    {
        WaitForSingleObject(g_title.ready, INFINITE);
        wchar_t text[TITLE_SIZE];
        AcquireSRWLockExclusive(&g_title.lock);
        HWND wnd = g_title.wnd;
        memcpy(text, g_title.text, sizeof text);
        ReleaseSRWLockExclusive(&g_title.lock);
        DWORD_PTR result;
        SendMessageTimeoutW(wnd, WM_SETTEXT, 0, (LPARAM)text, SMTO_ABORTIFHUNG, 1000, &result);
    }
}

static void write_title(HWND wnd, const wchar_t *text)
{
    if (owns(wnd))
    {
        SendMessageW(wnd, WM_SETTEXT, 0, (LPARAM)text);
        return;
    }
    static volatile LONG started; // a game may present from several threads
    if (!InterlockedExchange(&started, 1))
    {
        g_title.ready = CreateEventW(NULL, FALSE, FALSE, NULL);
        HANDLE t = g_title.ready ? CreateThread(NULL, 0, title_thread, NULL, 0, NULL) : NULL;
        if (t)
            CloseHandle(t);
        else
            wl_log("display: no thread for the window's title (%lu): not written", GetLastError());
    }
    AcquireSRWLockExclusive(&g_title.lock);
    g_title.wnd = wnd;
    wcscpy_s(g_title.text, TITLE_SIZE, text);
    ReleaseSRWLockExclusive(&g_title.lock);
    if (g_title.ready)
        SetEvent(g_title.ready);
}

// The game's name between brackets, the frames per second and the build in the window's title, once
// a second: "<the game's title> [segarally3] - 59.9 fps - windowsloader <version> <edition>" (the
// brackets let BackForceFeeder find the game). Timed by Windows' performance counter (not the game's,
// which the pause stops): GetTickCount's 16 ms steps would make the tenth a guess.
// [Display] SHOW_FRAME: the number of the frame presented too ("frame 1234", the agent's count, from
// the start), the title then written 4 times a second: a game that stops presenting keeps its last one
static void title_fps(HWND wnd)
{
    static wchar_t title[128];
    static int got;
    static unsigned frames;
    static double fps = -1;
    static LONGLONG since, written, freq;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!freq)
    {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        freq = f.QuadPart;
    }
    frames++;
    if (!since)
        since = written = now.QuadPart;
    double seconds = (double)(now.QuadPart - since) / (double)freq;
    int showFrame = g_showFrame != 0;
    if (seconds >= 1)
    {
        fps = frames / seconds;
        frames = 0;
        since = now.QuadPart;
    }
    else if (!showFrame || fps < 0 || (double)(now.QuadPart - written) / (double)freq < 0.25)
        return;
    written = now.QuadPart;
    if (!got)
    {
        got = 1;
        // Read without a message: GetWindowText sends WM_GETTEXT to the window's thread and waits
        // for it (Crazy Speed's loading thread presents while its main thread waits on a lock the
        // loading thread holds: both would stop for good)
        InternalGetWindowText(wnd, title, 128);
    }
    wchar_t text[TITLE_SIZE]; // the title (128 at most) and the rest fit
    int n = swprintf(text, TITLE_SIZE, L"%s", title);
    if (strcmp(wl_game_name(), "unknown"))
        n += swprintf(text + n, TITLE_SIZE - n, L"%s[%S]", n ? L" " : L"", wl_game_name());
    if (showFrame)
        n += swprintf(text + n, TITLE_SIZE - n, L"%sframe %u", n ? L" - " : L"", wl_d3d9_frames());
    swprintf(text + n, TITLE_SIZE - n, L"%s%.1f fps - windowsloader %S %S", n ? L" - " : L"", fps, WL_BUILD_VERSION, WL_EDITION);
    write_title(wnd, text);
}

void wl_display_title(HWND wnd)
{
    if (wnd)
        title_fps(wnd);
}

const RECT *wl_display_dest(void)
{
    static int f11Was, frames;
    if (!g_wnd)
        return NULL;
    title_fps(g_wnd);
    focus_step();

    int f11 = focus_is_ours() && (GetAsyncKeyState(VK_F11) & 0x8000);
    if ((f11 && !f11Was) || InterlockedExchange(&g_toggle, 0))
    {
        // Window <-> the full screen chosen (BORDERLESS when the mode chosen is a window), stretched
        // or not as it was; not saved: DISPLAY_MODE stays the one chosen
        int mode = g_mode, chosen = g_modeChosen;
        int stretch = mode == WL_MODE_WINDOW_STRETCH || mode == WL_MODE_FULLSCREEN_STRETCH || mode == WL_MODE_BORDERLESS_STRETCH;
        int real = chosen == WL_MODE_FULLSCREEN || chosen == WL_MODE_FULLSCREEN_STRETCH;
        int next = mode == WL_MODE_WINDOW || mode == WL_MODE_WINDOW_STRETCH
                       ? (real ? (stretch ? WL_MODE_FULLSCREEN_STRETCH : WL_MODE_FULLSCREEN) : (stretch ? WL_MODE_BORDERLESS_STRETCH : WL_MODE_BORDERLESS))
                       : (stretch ? WL_MODE_WINDOW_STRETCH : WL_MODE_WINDOW);
        InterlockedExchange(&g_mode, next);
        InterlockedExchange(&g_apply, 1);
    }
    f11Was = f11;
    if (InterlockedExchange(&g_apply, 0))
    {
        if (owns(g_wnd) || !original_proc(g_wnd, NULL))
            apply_mode();
        else
            PostMessageW(g_wnd, g_applyMsg, 0, 0);
    }
    layout();

    // Bars only around a picture windowsloader places: one that fills the window has none to paint
    if (placed() && !g_full && (InterlockedExchange(&g_repaint, 0) || ++frames % 30 == 0))
        paint_bars();
    return g_copy && !g_full ? &g_dest : NULL;
}

const RECT *wl_display_source(void)
{
    return g_copy && view_kind() == VIEW_CROP ? &g_src : NULL;
}

int wl_display_gdi(void)
{
    return g_gdi && g_wnd;
}

// ------------------------------------------------------------------------------
// The picture drawn by GDI: whole, cut, or with the cut parts bent onto the edges
// ------------------------------------------------------------------------------

struct Dib
{
    BITMAPINFOHEADER h;
    DWORD masks[3];
};

// The rows top to bottom of src (picture pixels) into dst: from the first row shown, the DIB
// exactly those rows high (StretchDIBits' source origin is never in doubt)
static void draw_part(HDC dc, Dib *bi, const void *pixels, int pitch, const RECT &src, const RECT &dst)
{
    bi->h.biHeight = -(src.bottom - src.top);
    StretchDIBits(dc, dst.left, dst.top, dst.right - dst.left, dst.bottom - dst.top, src.left, 0, src.right - src.left, src.bottom - src.top,
                  (const unsigned char *)pixels + (size_t)src.top * pitch, (BITMAPINFO *)bi, DIB_RGB_COLORS, SRCCOPY);
}

// CROP_BARREL, taken from linuxloader (src/loader/graphics/blitStretching.c: barrelSetup, barrelArc,
// barrelSource; linuxloader's license):
// the cropped aspect ratios keep the frame's middle (BARREL_CENTER of it) as the crop shows it, and
// bend the parts the crop would cut onto the frame's edges, as on a cylinder seen from the front: a
// point at the arc s from the middle's edge shows at sin(s / R), R the cylinder's radius
// (BARREL_RADIUS), scaled so that the picture's edge lands on the frame's; a quarter turn at most.
// Along the cropped axis, in frames: the crop keeps a share k of the picture, which is 1 / k frames
// long; d, a point of the frame from 0 to 1, shows the picture at barrel_source(d)
struct Barrel
{
    double k;          // the share of the picture the crop keeps
    double edge;       // each edge's width, in frames
    double startLeft;  // where the middle starts in the picture, from 0 to 1 (left or top)
    double startRight; // where it ends
    double arcLeft;    // the picture beyond the middle on each side, in frames
    double arcRight;
    double angleLeft;  // the turn of the cylinder each side's picture takes, in radians
    double angleRight;
};

static Barrel barrel_setup(double k, double kept)
{
    Barrel b;
    double center = g_barrelCenter / 100.0, radius = g_barrelRadius / 100.0;
    double start = (1.0 - k) * kept; // the crop's window in the picture
    b.k = k;
    b.edge = (1.0 - center) / 2.0;
    b.startLeft = start + k * (1.0 - center) / 2.0;
    b.startRight = start + k * (1.0 + center) / 2.0;
    b.arcLeft = b.startLeft / k;
    b.arcRight = (1.0 - b.startRight) / k;
    // An edge with more picture than room bends; with less it only stretches
    b.angleLeft = b.arcLeft > b.edge ? fmin(b.arcLeft / radius, 3.14159265358979 / 2.0) : 0.0;
    b.angleRight = b.arcRight > b.edge ? fmin(b.arcRight / radius, 3.14159265358979 / 2.0) : 0.0;
    return b;
}

// x from the middle's edge outward, 0 to the edge's width: the arc of picture shown there
static double barrel_arc(double x, double edge, double arc, double angle)
{
    if (edge <= 0.0)
        return 0.0;
    if (angle < 1e-4)
        return arc * x / edge;
    return arc * asin(sin(angle) * x / edge) / angle;
}

static double barrel_source(const Barrel *b, double d)
{
    if (d < b->edge)
        return b->startLeft - b->k * barrel_arc(b->edge - d, b->edge, b->arcLeft, b->angleLeft);
    if (d > 1.0 - b->edge)
        return b->startRight + b->k * barrel_arc(d - (1.0 - b->edge), b->edge, b->arcRight, b->angleRight);
    return b->startLeft + b->k * (d - b->edge);
}

// The bent picture: along the cropped axis each of the frame's columns (or rows) takes the
// picture's column (row) barrel_source gives, into a picture the frame's size on that axis, which
// StretchDIBits then scales on the other one. 0 when there is nothing to bend.
static int draw_barrel(HDC dc, Dib *bi, const void *pixels, int pitch, int width, int height)
{
    static unsigned char *bent;
    static size_t bentSize;
    static int *map;
    static int mapSize;
    double own = (double)width / height, frameShape = frame_aspect();
    int dw = g_dest.right - g_dest.left, dh = g_dest.bottom - g_dest.top, bpp = bi->h.biBitCount / 8;
    if (fabs(own - frameShape) < 1e-6 || dw <= 0 || dh <= 0)
        return 0;
    int horizontal = own > frameShape;
    Barrel b = barrel_setup(horizontal ? frameShape / own : own / frameShape, (g_cropPosition + 100) / 200.0);
    int count = horizontal ? dw : dh, along = horizontal ? width : height;
    int outW = horizontal ? dw : width, outH = horizontal ? height : dh;
    size_t row = ((size_t)outW * bpp + 3) & ~(size_t)3, size = row * outH;
    if (count > mapSize)
    {
        free(map);
        map = (int *)malloc(sizeof(int) * count);
        mapSize = map ? count : 0;
    }
    if (size > bentSize)
    {
        free(bent);
        bent = (unsigned char *)malloc(size);
        bentSize = bent ? size : 0;
    }
    if (!map || !bent)
        return 0;
    for (int i = 0; i < count; i++)
    {
        int s = (int)floor(barrel_source(&b, (i + 0.5) / count) * along);
        map[i] = s < 0 ? 0 : s >= along ? along - 1 : s;
    }
    const unsigned char *in = (const unsigned char *)pixels;
    if (horizontal)
    {
        for (int y = 0; y < height; y++)
        {
            const unsigned char *src = in + (size_t)y * pitch;
            unsigned char *dst = bent + (size_t)y * row;
            if (bpp == 4)
                for (int x = 0; x < dw; x++)
                    ((DWORD *)dst)[x] = ((const DWORD *)src)[map[x]];
            else
                for (int x = 0; x < dw; x++)
                    ((WORD *)dst)[x] = ((const WORD *)src)[map[x]];
        }
    }
    else
        for (int y = 0; y < dh; y++)
            memcpy(bent + (size_t)y * row, in + (size_t)map[y] * pitch, (size_t)width * bpp);
    bi->h.biWidth = outW;
    bi->h.biHeight = -outH;
    StretchDIBits(dc, g_dest.left, g_dest.top, dw, dh, 0, 0, outW, outH, bent, (BITMAPINFO *)bi, DIB_RGB_COLORS, SRCCOPY);
    return 1;
}

// A game that does not wait for the screen is not slowed down by the copy: its picture is copied
// at most once per refresh of the screen (from 3/4 of its period, so that a game at the screen's
// pace keeps every frame), its other frames only presented to the hidden window. Wasteland Racers
// 2071 loads one texture per frame on its "Get Ready To Race" screen: a copy each frame (its
// 2560x1440 multisampled back buffer read back and stretched by GDI, about 60 a second instead of
// several hundred) would make its map's loading some ten times as long
int wl_display_gdi_due(int immediate)
{
    if (!immediate)
        return 1;
    static LONGLONG period, last;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!period)
    {
        LARGE_INTEGER freq;
        QueryPerformanceFrequency(&freq);
        DEVMODEW dm;
        memset(&dm, 0, sizeof dm);
        dm.dmSize = sizeof dm;
        DWORD hz = EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1 ? dm.dmDisplayFrequency : 60;
        period = freq.QuadPart * 3 / 4 / hz;
        wl_log("display: the game does not wait for the screen: its picture copied about once per refresh (%lu Hz)", hz);
    }
    if (now.QuadPart - last < period)
        return 0;
    last = now.QuadPart;
    return 1;
}

void wl_display_gdi_draw(const void *pixels, int pitch, int width, int height, int bits, int green6)
{
    Dib bi;
    memset(&bi, 0, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = pitch / (bits / 8); // the rows' length; the picture's width taken below
    bi.h.biHeight = -height;           // top-down
    bi.h.biPlanes = 1;
    bi.h.biBitCount = (WORD)bits;
    bi.h.biCompression = bits == 16 ? BI_BITFIELDS : BI_RGB;
    if (bits == 16 && green6)
        bi.masks[0] = 0xF800, bi.masks[1] = 0x07E0, bi.masks[2] = 0x001F;
    else if (bits == 16)
        bi.masks[0] = 0x7C00, bi.masks[1] = 0x03E0, bi.masks[2] = 0x001F;
    RECT r;
    wl_display_picture(&r);
    HDC dc = GetDC(g_wnd);
    if (!dc)
        return;
    SetStretchBltMode(dc, COLORONCOLOR);
    int kind = view_kind();
    if (kind == VIEW_FIT || kind == VIEW_FILL || width <= 0 || height <= 0)
    {
        StretchDIBits(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, 0, 0, width, height, pixels, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
        ReleaseDC(g_wnd, dc);
        return;
    }
    Dib whole = bi;
    if (kind != VIEW_BARREL || !draw_barrel(dc, &bi, pixels, pitch, width, height))
        draw_part(dc, &bi, pixels, pitch, crop_source(width, height, 0), g_dest);

    // The menu over a cut or bent picture: its part of the back buffer at the whole picture's
    // scale, centred on the frame (where the mouse is read), within the frame
    RECT m, all = {0, 0, width, height};
    if (wl_menu_rect(&m) && IntersectRect(&m, &m, &all))
    {
        int pw = r.right - r.left, ph = r.bottom - r.top;
        RECT to = {r.left + MulDiv(m.left, pw, width), r.top + MulDiv(m.top, ph, height), r.left + MulDiv(m.right, pw, width),
                   r.top + MulDiv(m.bottom, ph, height)};
        IntersectClipRect(dc, g_dest.left, g_dest.top, g_dest.right, g_dest.bottom);
        draw_part(dc, &whole, pixels, pitch, m, to);
        SelectClipRgn(dc, NULL);
    }
    ReleaseDC(g_wnd, dc);
}

HWND wl_display_hwnd(void)
{
    return g_wnd;
}

void wl_display_picture(RECT *r)
{
    if (placed() || g_glPicture)
        *r = g_pic;
    else
        GetClientRect(g_wnd, r);
}

int wl_display_frame(RECT *r)
{
    if (!g_wnd)
        return 0;
    *r = g_dest;
    return 1;
}

// ------------------------------------------------------------------------------
// What the window shows
// ------------------------------------------------------------------------------

int wl_display_screenshot(const char *path)
{
    if (!g_wnd)
        return 0;
    // An OpenGL game's window is read back by OpenGL (glhook.cpp): the screen's copy misses it on a
    // screen scaled for a game not aware of it
    if (g_glPicture)
        return wl_window_shot(path, 5000);
    RECT c;
    GetClientRect(g_wnd, &c);
    POINT o = {0, 0};
    ClientToScreen(g_wnd, &o);
    int w = c.right, h = c.bottom;
    if (w <= 0 || h <= 0)
        return 0;

    HDC screen = GetDC(NULL);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = h; // bottom-up, as a BMP file
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 24;
    void *bits = NULL;
    HBITMAP bmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    int ok = 0;
    if (bmp)
    {
        HGDIOBJ old = SelectObject(mem, bmp);
        // What the screen shows there; PrintWindow (the window's content even when covered) only
        // when that is all black: it misses the Direct3D picture of some windows
        int row = (w * 3 + 3) & ~3;
        ok = BitBlt(mem, 0, 0, w, h, screen, o.x, o.y, SRCCOPY);
        GdiFlush();
        int black = 1;
        for (size_t i = 0; ok && black && i < (size_t)row * h; i += 7)
            black = ((unsigned char *)bits)[i] == 0;
        if (!ok || black)
            ok = PrintWindow(g_wnd, mem, PW_CLIENTONLY | 0x2 /* PW_RENDERFULLCONTENT */) || ok;
        SelectObject(mem, old);
        GdiFlush();
        wl_busy_enter(); // windowsloader's own file, where the agent asked: not the game's (no write folder)
        wl_files_allow_writes(1);
        FILE *f = ok ? fopen(path, "wb") : NULL;
        wl_files_allow_writes(0);
        wl_busy_leave();
        if (f)
        {
            BITMAPFILEHEADER fh = {};
            fh.bfType = 0x4D42;
            fh.bfOffBits = sizeof fh + sizeof bi.bmiHeader;
            fh.bfSize = fh.bfOffBits + (DWORD)row * h;
            fwrite(&fh, sizeof fh, 1, f);
            fwrite(&bi.bmiHeader, sizeof bi.bmiHeader, 1, f);
            fwrite(bits, 1, (size_t)row * h, f);
            fclose(f);
        }
        else
            ok = 0;
        DeleteObject(bmp);
    }
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
    return ok;
}
