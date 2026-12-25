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

// The game picker, shown when windowsloader.exe starts without a game, the way linuxloader's is
// (itself laid out as sm2-emu's): the games found in the games folder as a list, a description
// pane, Enter to play. The game runs through windowsloader.exe again, in a process of its own, and
// the picker comes back when it ends. Dear ImGui on Win32 and Direct3D 11.
//
// The games folder: [Launcher] GAMES_DIR of windowsloader.ini, else a "games" folder beside this
// program or one or two levels up (C:\Arcade\Games for C:\Arcade\Emulators\windowsloader). Each
// folder of it is a game when a program of the table (gamelist.cpp) is found in it, six levels
// down at most. A picture of the game, when its folder has one: snap, title, art or cover, or the
// folder's own name, .png or .jpg.

#include <windows.h>
#include <d3d11.h>
#include <shellapi.h> // ShellExecuteW
#include <shobjidl.h>
#include <wincodec.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "imgui.h"
#include "backends/imgui_impl_dx11.h"
#include "backends/imgui_impl_win32.h"

#include "bindui.h"
#include "gameoptions.h"
#include "gamelist.h"
#include "lang.h"
#include "pads.h"
#include "picker.h"
#include "wlshared.h"
#include "writedir.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

struct Entry
{
    const WlKnownGame *game;
    int otherVersion; // another version of game's (gamelist.h): listed, not supported
    wchar_t folder[MAX_PATH];
    wchar_t exe[MAX_PATH];
    int depth;
    char title[300];      // the game's, "(version non prise en charge)" for another version
    char label[512];      // in the list
    char folderName[512]; // UTF-8, as the others below
    char exeShown[MAX_PATH * 3]; // the program's name
    char exeDir[MAX_PATH * 3];   // the folder it was found in, its full path
    char args[256];
    ID3D11ShaderResourceView *art;
    int artW, artH, artTried;
    int missing; // a game of the table not in the games folder ([Launcher] SHOW_MISSING_GAMES): shown greyed, not played
};

static Entry *g_entries;
static int g_count, g_found;     // the list's entries, those of them in the games folder
static bool g_showMissing;       // [Launcher] SHOW_MISSING_GAMES: the table's games not found listed too
static char g_launchStatus[MAX_PATH * 3 + 96]; // the last launch file made, or why not, for g_launchStatusFor
static int g_launchStatusFor = -1;
static wchar_t g_selfDir[MAX_PATH], g_selfPath[MAX_PATH], g_ini[MAX_PATH], g_gamesDir[MAX_PATH];
static wchar_t g_controls[MAX_PATH]; // the controls.ini the games read (the write folder's when there is one)
static wchar_t g_logDir[MAX_PATH]; // windowsloader.log's: this program's folder, or the write folder
static int g_iniReadOnly;          // a write folder that cannot be written: g_ini only read (writedir.h)
static bool g_log = true;          // [Launcher] LOG: the games' log (writedir.h), from the next start
static int g_focusSelected = 1; // the keyboard's focus to put back on the chosen game
static ULONGLONG g_keysFrom;     // the shortcuts wait until then: Escape still held from the game does not quit
static char g_message[4096];     // shown over the picker until closed (a game that would not start)
static ID3D11Device *g_dev;
static ID3D11DeviceContext *g_ctx;
static IDXGISwapChain *g_swap;
static ID3D11RenderTargetView *g_rtv;
static UINT g_resizeW, g_resizeH;
static int g_retitle; // the language changed: the window's title too

// A UTF-8 text (wl_tr's) for Windows' own windows
static const wchar_t *wide(const char *text, wchar_t *out, int size)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, text, -1, out, size))
        out[0] = 0;
    return out;
}

// ------------------------------------------------------------------------------
// The games folder and its games
// ------------------------------------------------------------------------------

static int is_dir(const wchar_t *path)
{
    DWORD a = GetFileAttributesW(path);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static void find_games_dir(void)
{
    // [Launcher] GAMES_DIR, linuxloader's key; [Picker] GAMES_DIR, the earlier releases'
    wchar_t v[MAX_PATH] = L"";
    GetPrivateProfileStringW(L"Launcher", L"GAMES_DIR", L"", v, MAX_PATH, g_ini);
    if (!v[0])
        GetPrivateProfileStringW(L"Picker", L"GAMES_DIR", L"", v, MAX_PATH, g_ini);
    if (v[0])
    {
        wchar_t joined[MAX_PATH];
        if (v[1] == L':' || (v[0] == L'\\' && v[1] == L'\\'))
            wcscpy_s(joined, MAX_PATH, v);
        else
            swprintf(joined, MAX_PATH, L"%s\\%s", g_selfDir, v);
        DWORD n = GetFullPathNameW(joined, MAX_PATH, g_gamesDir, NULL);
        if (!n || n >= MAX_PATH) // longer than MAX_PATH too: not copied
            wcscpy_s(g_gamesDir, MAX_PATH, joined);
        return;
    }
    static const wchar_t *tries[] = {L"games", L"..\\games", L"..\\..\\games"};
    for (int i = 0; i < 3; i++)
    {
        wchar_t joined[MAX_PATH];
        swprintf(joined, MAX_PATH, L"%s\\%s", g_selfDir, tries[i]);
        DWORD n = GetFullPathNameW(joined, MAX_PATH, g_gamesDir, NULL);
        if (n && n < MAX_PATH && is_dir(g_gamesDir))
            return;
    }
    swprintf(g_gamesDir, MAX_PATH, L"%s\\games", g_selfDir);
}

// The shallowest program of the table under dir, a supported version first, depth levels down at most (e->depth: the levels
// that were left where it was found, so the larger the shallower)
static void find_program(const wchar_t *dir, int depth, Entry *e)
{
    wchar_t pattern[MAX_PATH];
    swprintf(pattern, MAX_PATH, L"%s\\*", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(pattern, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do
    {
        if (fd.cFileName[0] == L'.' && (!fd.cFileName[1] || (fd.cFileName[1] == L'.' && !fd.cFileName[2])))
            continue;
        wchar_t path[MAX_PATH];
        swprintf(path, MAX_PATH, L"%s\\%s", dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            // Below: only when it can still give a better one
            if (depth > 1 && (!e->game || e->otherVersion || depth - 1 > e->depth) &&
                !(fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_REPARSE_POINT)))
                find_program(path, depth - 1, e);
        }
        else if ((!e->game || depth > e->depth || e->otherVersion) && wl_known_program_name(fd.cFileName))
        {
            int other;
            const WlKnownGame *g = wl_known_game(path, &other);
            // A supported version before another one, however deep; then the shallowest
            if (g && (!e->game || (e->otherVersion && !other) || (!e->otherVersion == !other && depth > e->depth)))
            {
                e->game = g;
                e->otherVersion = other;
                e->depth = depth;
                wcscpy_s(e->exe, MAX_PATH, path);
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void free_entries(void)
{
    for (int i = 0; i < g_count; i++)
        if (g_entries[i].art)
            g_entries[i].art->Release();
    free(g_entries);
    g_entries = NULL;
    g_count = 0;
}

static int by_label(const void *a, const void *b)
{
    return _stricmp(((const Entry *)a)->label, ((const Entry *)b)->label);
}

// The game's title without the version its entry is for ("Mario Kart Arcade GP DX 1.10")
static void base_title(const WlKnownGame *game, char *out, size_t size)
{
    snprintf(out, size, "%s", game->title);
    size_t tl = strlen(out), vl = strlen(game->version);
    if (vl && tl > vl && !strcmp(out + tl - vl, game->version))
    {
        out[tl - vl] = 0;
        tl -= vl;
        if (tl >= 4 && !strcmp(out + tl - 4, "Ver."))
            out[tl -= 4] = 0;
        while (tl && out[tl - 1] == ' ')
            out[--tl] = 0;
    }
}

static void add_entry(const Entry *e, int *cap)
{
    if (g_count == *cap)
    {
        *cap = *cap ? *cap * 2 : 32;
        g_entries = (Entry *)realloc(g_entries, *cap * sizeof(Entry));
    }
    g_entries[g_count++] = *e;
}

static void scan_games(void)
{
    free_entries();
    g_found = 0;
    g_launchStatus[0] = 0;
    g_launchStatusFor = -1;
    wchar_t pattern[MAX_PATH];
    swprintf(pattern, MAX_PATH, L"%s\\*", g_gamesDir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    int cap = 0;
    if (h != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.')
                continue;
            Entry e;
            memset(&e, 0, sizeof e);
            swprintf(e.folder, MAX_PATH, L"%s\\%s", g_gamesDir, fd.cFileName);
            find_program(e.folder, 7, &e);
            if (!e.game)
                continue;
            wl_utf8(fd.cFileName, e.folderName, sizeof e.folderName);
            {
                wchar_t exeDir[MAX_PATH];
                wcscpy_s(exeDir, MAX_PATH, e.exe);
                wchar_t *slash = wcsrchr(exeDir, L'\\');
                wl_utf8(slash ? slash + 1 : exeDir, e.exeShown, sizeof e.exeShown);
                if (slash)
                    *slash = 0;
                wl_utf8(exeDir, e.exeDir, sizeof e.exeDir);
            }
            if (e.game->args)
                wl_utf8(e.game->args, e.args, sizeof e.args);
            if (e.otherVersion)
            {
                char title[256];
                base_title(e.game, title, sizeof title);
                snprintf(e.title, sizeof e.title, "%s (%s)", title, wl_tr("version non prise en charge"));
            }
            else
                snprintf(e.title, sizeof e.title, "%s", e.game->title);
            snprintf(e.label, sizeof e.label, "%s", e.title);
            add_entry(&e, &cap);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    g_found = g_count;
    // The table's games not found (any version of them), once each by their short name, greyed in the list
    for (int t = 0; g_showMissing && t < g_wlKnownGameCount; t++)
    {
        const WlKnownGame *g = &g_wlKnownGames[t];
        int listed = 0;
        for (int i = 0; i < g_count && !listed; i++)
            listed = !strcmp(g_entries[i].game->name, g->name);
        if (listed)
            continue;
        Entry e;
        memset(&e, 0, sizeof e);
        e.game = g;
        e.missing = 1;
        e.artTried = 1;
        base_title(g, e.title, sizeof e.title);
        snprintf(e.label, sizeof e.label, "%s", e.title);
        if (g->args)
            wl_utf8(g->args, e.args, sizeof e.args);
        add_entry(&e, &cap);
    }
    // The same game in several folders (Sega Rally 3's editions): the folder's name tells them apart
    for (int i = 0; i < g_found; i++)
        for (int k = 0; k < g_found; k++)
            if (k != i && g_entries[k].game == g_entries[i].game && g_entries[k].otherVersion == g_entries[i].otherVersion)
            {
                snprintf(g_entries[i].label, sizeof g_entries[i].label, "%s (%s)", g_entries[i].title, g_entries[i].folderName);
                break;
            }
    qsort(g_entries, g_count, sizeof(Entry), by_label);
    g_focusSelected = 1;
}

// ------------------------------------------------------------------------------
// The game's picture (WIC)
// ------------------------------------------------------------------------------

static ID3D11ShaderResourceView *load_picture(const wchar_t *path, int *w, int *h)
{
    IWICImagingFactory *factory = NULL;
    IWICBitmapDecoder *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICFormatConverter *rgba = NULL;
    ID3D11ShaderResourceView *view = NULL;
    unsigned char *pixels = NULL;
    UINT width = 0, height = 0;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateDecoderFromFilename(path, NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(factory->CreateFormatConverter(&rgba)) &&
        SUCCEEDED(rgba->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, NULL, 0, WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(rgba->GetSize(&width, &height)) && width && height && width <= 8192 && height <= 8192 &&
        (pixels = (unsigned char *)malloc((size_t)width * height * 4)) != NULL && SUCCEEDED(rgba->CopyPixels(NULL, width * 4, width * height * 4, pixels)))
    {
        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = width;
        desc.Height = height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data = {pixels, width * 4, 0};
        ID3D11Texture2D *texture = NULL;
        if (SUCCEEDED(g_dev->CreateTexture2D(&desc, &data, &texture)))
        {
            g_dev->CreateShaderResourceView(texture, NULL, &view);
            texture->Release();
            *w = (int)width;
            *h = (int)height;
        }
    }
    free(pixels);
    if (rgba)
        rgba->Release();
    if (frame)
        frame->Release();
    if (decoder)
        decoder->Release();
    if (factory)
        factory->Release();
    return view;
}

static void load_art(Entry *e)
{
    e->artTried = 1;
    static const wchar_t *names[] = {L"snap", L"title", L"art", L"cover", NULL};
    static const wchar_t *exts[] = {L".png", L".jpg"};
    const wchar_t *own = wcsrchr(e->folder, L'\\');
    for (int i = 0; i < 5 && !e->art; i++)
        for (int k = 0; k < 2 && !e->art; k++)
        {
            wchar_t path[MAX_PATH];
            swprintf(path, MAX_PATH, L"%s\\%s%s", e->folder, names[i] ? names[i] : own + 1, exts[k]);
            if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES)
                e->art = load_picture(path, &e->artW, &e->artH);
        }
}

// ------------------------------------------------------------------------------
// Playing a game: windowsloader.exe with it, waited for
// ------------------------------------------------------------------------------

// The end of what the launcher writes (UTF-8): its own errors, which come before the game's log
struct Tail
{
    HANDLE pipe;
    char text[2048];
    int len;
};

static DWORD WINAPI read_tail(LPVOID param)
{
    Tail *t = (Tail *)param;
    char chunk[1024];
    DWORD rd;
    while (ReadFile(t->pipe, chunk, sizeof chunk, &rd, NULL) && rd)
    {
        int keep = (int)sizeof t->text - 1 - (int)rd;
        if (t->len > keep)
        {
            memmove(t->text, t->text + t->len - keep, keep);
            t->len = keep;
        }
        memcpy(t->text + t->len, chunk, rd);
        t->len += rd;
        t->text[t->len] = 0;
    }
    return 0;
}

static void play(HWND wnd, const Entry *e)
{
    if (e->missing)
        return;
    wchar_t cmd[4096];
    // --quiet: the game's log stays in its file (windowsloader.log in g_logDir), the pipe only gets
    // the launcher's messages. The cabinet's arguments (the game list's args) are the launcher's to
    // add (game_cabinet_args), as for a game started from the command line
    swprintf(cmd, 4096, L"\"%s\" --quiet \"%s\"", g_selfPath, e->exe);
    static Tail tail;
    tail.len = 0;
    tail.text[0] = 0;
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE out = NULL;
    if (!CreatePipe(&tail.pipe, &out, &sa, 0))
        tail.pipe = out = NULL;
    else
        SetHandleInformation(tail.pipe, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = {sizeof si};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = out;
    PROCESS_INFORMATION pi;
    BOOL started = CreateProcessW(g_selfPath, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, g_selfDir, &si, &pi);
    DWORD err = GetLastError();
    if (out)
        CloseHandle(out); // the launcher's copy is the only one left: the pipe ends with it
    if (!started)
    {
        if (tail.pipe)
            CloseHandle(tail.pipe);
        char exe[MAX_PATH * 3];
        wl_utf8(e->exe, exe, sizeof exe);
        snprintf(g_message, sizeof g_message, wl_tr("Impossible de lancer %s (erreur %lu)."), exe, err);
        return;
    }
    HANDLE reader = tail.pipe ? CreateThread(NULL, 0, read_tail, &tail, 0, NULL) : NULL;
    CloseHandle(pi.hThread);
    // The picker in front passes its right to put a window in front to the launcher, which passes it
    // to the game: hidden, the picker is no longer the program in front
    AllowSetForegroundWindow(pi.dwProcessId);
    ShowWindow(wnd, SW_HIDE);
    ULONGLONG start = GetTickCount64();
    for (;;)
    {
        DWORD r = MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, INFINITE, QS_ALLINPUT);
        if (r != WAIT_OBJECT_0 + 1)
            break;
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    if (reader)
    {
        // A program the game left running may still hold the pipe
        if (WaitForSingleObject(reader, 1000) == WAIT_TIMEOUT)
        {
            CancelSynchronousIo(reader);
            WaitForSingleObject(reader, 1000);
        }
        CloseHandle(reader);
    }
    if (tail.pipe)
        CloseHandle(tail.pipe);
    ShowWindow(wnd, SW_SHOW);
    SetForegroundWindow(wnd);
    // Stopped at once: most likely the launcher's error (a missing DLL, a program it cannot
    // start), told on its output, there being no console
    if (code && GetTickCount64() - start < 10000)
    {
        char dir[MAX_PATH * 3];
        wl_utf8(g_logDir, dir, sizeof dir);
        if (g_log)
            snprintf(g_message, sizeof g_message,
                     wl_tr("Le jeu s'est arrêté aussitôt (code %ld).\n\n%s%sLe journal du jeu, s'il a démarré : %s\\windowsloader.log."), (long)code,
                     tail.text, tail.len ? "\n" : "", dir);
        else
            snprintf(g_message, sizeof g_message,
                     wl_tr("Le jeu s'est arrêté aussitôt (code %ld).\n\n%s%sPas de journal : cocher « Journal » et relancer le jeu."), (long)code,
                     tail.text, tail.len ? "\n" : "");
    }
    ImGui::GetIO().ClearInputKeys(); // the keys the game had are not the picker's
    g_keysFrom = GetTickCount64() + 600;
    g_focusSelected = 1;
}

// ------------------------------------------------------------------------------
// The list's menu (right click), as linuxloader's picker has it
// ------------------------------------------------------------------------------

// The game's own settings file, <short name>.ini beside windowsloader.ini (settings.h: read in its
// place when it is there)
static void own_ini(const Entry *e, wchar_t *out)
{
    const wchar_t *slash = wcsrchr(g_ini, L'\\');
    swprintf(out, MAX_PATH, L"%.*s%S.ini", slash ? (int)(slash + 1 - g_ini) : 0, g_ini, e->game->name);
}

// A path in a batch file's text: % doubled, else read as a variable
static void batch_text(const wchar_t *path, char *out, size_t size)
{
    char text[MAX_PATH * 3];
    wl_utf8(path, text, sizeof text);
    size_t k = 0;
    for (size_t i = 0; text[i] && k < size - 3; i++)
    {
        out[k++] = text[i];
        if (text[i] == '%')
            out[k++] = '%';
    }
    out[k] = 0;
}

// A file beside windowsloader.ini (this program's folder, or the write folder, [Paths] WRITE_DIR),
// named after the game, that starts it as the picker does (play): a batch file, its paths in UTF-8
// (chcp 65001), this program found beside it, or by its whole path from a write folder. Nothing is
// written when the write folder cannot be (g_iniReadOnly). Another game's file
// of that name, or one changed by hand, is kept: "<name> (2).bat" and so on; the same game's own,
// unchanged, is written again.
static void write_launch_file(const Entry *e, int index)
{
    g_launchStatusFor = index;
    if (g_iniReadOnly)
    {
        snprintf(g_launchStatus, sizeof g_launchStatus, "%s", wl_tr("Rien n'est sauvegardé : le dossier d'écriture ne peut pas être écrit"));
        return;
    }
    char name[300] = "";
    size_t n = 0;
    for (const char *c = e->title; *c && n < sizeof name - 1; c++)
        if (!strchr("<>:\"/\\|?*", *c) && (unsigned char)*c >= 32)
            name[n++] = *c;
    while (n && (name[n - 1] == ' ' || name[n - 1] == '.'))
        n--;
    name[n] = 0;
    if (!n)
        snprintf(name, sizeof name, "game");
    wchar_t folder[MAX_PATH];
    wcscpy_s(folder, MAX_PATH, g_ini);
    wchar_t *iniName = wcsrchr(folder, L'\\');
    if (iniName)
        *iniName = 0;
    const int beside = !_wcsicmp(folder, g_selfDir);
    char exe[MAX_PATH * 6], self[MAX_PATH * 6], dir[MAX_PATH * 6] = "%~dp0";
    batch_text(e->exe, exe, sizeof exe);
    if (beside)
    {
        const wchar_t *selfName = wcsrchr(g_selfPath, L'\\');
        char file[MAX_PATH * 6 - 8];
        batch_text(selfName ? selfName + 1 : g_selfPath, file, sizeof file);
        snprintf(self, sizeof self, "%%~dp0%s", file);
    }
    else
    {
        batch_text(g_selfPath, self, sizeof self);
        batch_text(g_selfDir, dir, sizeof dir);
    }
    char body[MAX_PATH * 20];
    snprintf(body, sizeof body, "@echo off\r\nchcp 65001 >nul\r\ncd /d \"%s\"\r\nstart \"\" \"%s\" \"%s\"\r\n", dir, self, exe);
    size_t bodyLen = strlen(body);
    wchar_t file[MAX_PATH];
    for (int k = 1; k < 100; k++)
    {
        char u8[MAX_PATH * 3];
        if (k == 1)
            snprintf(u8, sizeof u8, "%s.bat", name);
        else
            snprintf(u8, sizeof u8, "%s (%d).bat", name, k);
        wchar_t w[MAX_PATH];
        swprintf(file, MAX_PATH, L"%s\\%s", folder, wide(u8, w, MAX_PATH));
        HANDLE h = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE)
            break;
        char existing[sizeof body];
        DWORD rd = 0;
        BOOL same = ReadFile(h, existing, sizeof existing, &rd, NULL) && rd == bodyLen && !memcmp(existing, body, bodyLen);
        CloseHandle(h);
        if (same)
            break;
    }
    char shown[MAX_PATH * 3];
    wl_utf8(file, shown, sizeof shown);
    HANDLE h = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD wr = 0;
    BOOL ok = h != INVALID_HANDLE_VALUE && WriteFile(h, body, (DWORD)bodyLen, &wr, NULL) && wr == bodyLen;
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    snprintf(g_launchStatus, sizeof g_launchStatus, ok ? wl_tr("Fichier de lancement créé : %s") : wl_tr("Impossible d'écrire %s"), shown);
}

// A folder or a file opened as the Explorer opens it: the folder's window, the program set for .ini
static void open_path(const wchar_t *path)
{
    ShellExecuteW(NULL, L"open", path, NULL, NULL, SW_SHOWNORMAL);
}

// ------------------------------------------------------------------------------
// The games folder, chosen in a folder dialog
// ------------------------------------------------------------------------------

// The games folder the user gave (the field at the top, or the folder dialog): relative to this
// program's folder as [Launcher] GAMES_DIR, kept there, the list read again. 0 for a folder that
// is not there (the one before kept)
static char g_dirEdit[MAX_PATH * 3]; // the field at the top, UTF-8
static int g_dirMissing;            // the folder typed was not found

static int set_games_dir(const wchar_t *path)
{
    wchar_t joined[MAX_PATH], full[MAX_PATH];
    if (path[0] && (path[1] == L':' || (path[0] == L'\\' && path[1] == L'\\')))
        wcscpy_s(joined, MAX_PATH, path);
    else
        swprintf(joined, MAX_PATH, L"%s\\%s", g_selfDir, path);
    DWORD len = GetFullPathNameW(joined, MAX_PATH, full, NULL);
    if (!len || len >= MAX_PATH) // longer than MAX_PATH too: not copied
        wcscpy_s(full, MAX_PATH, joined);
    size_t n = wcslen(full);
    while (n > 3 && full[n - 1] == L'\\')
        full[--n] = 0;
    if (!path[0] || !is_dir(full))
    {
        g_dirMissing = 1;
        return 0;
    }
    g_dirMissing = 0;
    wcscpy_s(g_gamesDir, MAX_PATH, full);
    if (!g_iniReadOnly)
    {
        WritePrivateProfileStringW(L"Launcher", L"GAMES_DIR", g_gamesDir, g_ini);
        WritePrivateProfileStringW(L"Picker", L"GAMES_DIR", NULL, g_ini); // the old place, if any, gone
    }
    scan_games();
    return 1;
}

static void choose_games_dir(HWND wnd)
{
    IFileOpenDialog *dialog = NULL;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        return;
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    wchar_t title[128];
    dialog->SetTitle(wide(wl_tr("Dossier des jeux"), title, 128));
    IShellItem *start = NULL;
    if (SUCCEEDED(SHCreateItemFromParsingName(g_gamesDir, NULL, IID_PPV_ARGS(&start))))
    {
        dialog->SetFolder(start);
        start->Release();
    }
    IShellItem *chosen = NULL;
    if (SUCCEEDED(dialog->Show(wnd)) && SUCCEEDED(dialog->GetResult(&chosen)))
    {
        wchar_t *path = NULL;
        if (SUCCEEDED(chosen->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        {
            set_games_dir(path);
            CoTaskMemFree(path);
        }
        chosen->Release();
    }
    dialog->Release();
    ImGui::GetIO().ClearInputKeys();
}

// ------------------------------------------------------------------------------
// Direct3D 11 and the window
// ------------------------------------------------------------------------------

static void create_target(void)
{
    ID3D11Texture2D *back = NULL;
    if (SUCCEEDED(g_swap->GetBuffer(0, IID_PPV_ARGS(&back))))
    {
        g_dev->CreateRenderTargetView(back, NULL, &g_rtv);
        back->Release();
    }
}

static void release_target(void)
{
    if (g_rtv)
    {
        g_rtv->Release();
        g_rtv = NULL;
    }
}

static int create_device(HWND wnd)
{
    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = wnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL got;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, levels, 2, D3D11_SDK_VERSION, &sd, &g_swap, &g_dev, &got, &g_ctx);
    if (hr == DXGI_ERROR_UNSUPPORTED) // no graphics card: WARP, the processor's
        hr = D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, levels, 2, D3D11_SDK_VERSION, &sd, &g_swap, &g_dev, &got, &g_ctx);
    if (FAILED(hr))
        return 0;
    create_target();
    return 1;
}

static LRESULT CALLBACK wnd_proc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp)
{
    // A binding's input being captured (bindui.cpp): the keys are the capture's, not the buttons'
    // (Enter would press one); Escape cancels it. A key let go is told (the Enter that began it)
    int captured = wlbind::g_captureKeys && msg >= WM_KEYFIRST && msg <= WM_KEYLAST && wp != VK_ESCAPE && msg != WM_KEYUP && msg != WM_SYSKEYUP;
    if (captured && (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN))
        wl_pads_key_down(wp, lp);
    if (!captured && ImGui_ImplWin32_WndProcHandler(wnd, msg, wp, lp))
        return 1;
    switch (msg)
    {
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED)
        {
            g_resizeW = LOWORD(lp);
            g_resizeH = HIWORD(lp);
        }
        return 0;
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_KEYMENU) // Alt alone does not open a menu
            return 0;
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(wnd, msg, wp, lp);
}

// ------------------------------------------------------------------------------
// The picker's frame
// ------------------------------------------------------------------------------

static const char *state_text(int state, ImVec4 *color)
{
    switch (state)
    {
    case WL_GAME_PLAYS:
        *color = ImVec4(0.45f, 0.85f, 0.45f, 1);
        return wl_tr("Jouable");
    case WL_GAME_PARTLY:
        *color = ImVec4(0.95f, 0.75f, 0.3f, 1);
        return wl_tr("Jouable, avec des réserves");
    default:
        *color = ImVec4(0.9f, 0.45f, 0.4f, 1);
        return wl_tr("En cours : seule la course se joue");
    }
}

// A feature of the game (gamelist.h's WL_FEATURE_...), for its sheet
static const char *feature_text(int feature)
{
    return feature == WL_FEATURE_YES ? wl_tr("oui") : feature == WL_FEATURE_PARTLY ? wl_tr("en partie (voir GAMES.md)") : wl_tr("non");
}

// The whole text of a box too narrow for it (a 31 kHz screen's columns), under the mouse
static void hover_text(const char *name, const char *value)
{
    // Inside the screen: a line longer than 90 % of it is broken, at a '\\' or a space when it has
    // one (a folder's path has no space to break at), else where it reaches the edge
    float most = ImGui::GetMainViewport()->Size.x * 0.9f - ImGui::GetStyle().WindowPadding.x * 2;
    ImGui::BeginTooltip();
    if (name)
        ImGui::TextDisabled("%s", name);
    const char *line = value;
    while (*line)
    {
        const char *end = line, *lastBreak = NULL;
        while (*end && *end != '\n')
        {
            const char *next = end + 1;
            while ((*next & 0xC0) == 0x80) // a UTF-8 character whole
                next++;
            if (end > line && ImGui::CalcTextSize(line, next).x > most)
                break;
            if (*end == '\\' || *end == ' ')
                lastBreak = next;
            end = next;
        }
        if (*end && *end != '\n' && lastBreak && lastBreak > line)
            end = lastBreak;
        ImGui::TextUnformatted(line, end);
        line = *end == '\n' ? end + 1 : end;
    }
    ImGui::EndTooltip();
}

static void field(const char *name, const char *value)
{
    if (!value || !value[0])
        return;
    ImGui::TextDisabled("%s", name);
    int nameCut = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) && ImGui::CalcTextSize(name).x > ImGui::GetFontSize() * 9;
    ImGui::SameLine(ImGui::GetFontSize() * 9);
    // A word longer than the column (a folder's path) is cut at its edge: the whole text under the mouse
    int valueCut = ImGui::CalcTextSize(value).x > ImGui::GetContentRegionAvail().x;
    ImGui::TextWrapped("%s", value);
    if (nameCut || (valueCut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)))
        hover_text(name, value);
}

// The chosen game's settings, shown and saved without starting it: the pages of its Tab menu
// (src/hook/menu.cpp) that do not need the running game, as linuxloader's picker shows its own.
// Read from and written to the files the game reads at its start (src/hook/settings.h): its own
// <short name>.ini beside windowsloader.ini when it has one (the game then reads that file alone),
// else windowsloader.ini; the controls and the force feedback in controls.ini, one file for all the
// games. "Sauvegarder" writes to the file read, "Sauvegarder pour ce jeu" to the game's own file
// (made from a copy of the file read the first time), as the menu's buttons do. Values read as the
// game reads them (a box as true or false, empty the default); all taken at the game's next start.
#define PICKER_OPTIONS 32
#define PICKER_ROWS 96

struct IniRow
{
    char key[64];
    char value[1024], was[1024]; // as edited, as read (as much as the game reads)
};

// display.cpp's names, in the order of its enums
enum
{
    ASPECT_ORIGINAL,
    ASPECT_4_3,
    ASPECT_16_9,
    ASPECT_4_3_LETTERBOX,
    ASPECT_4_3_STRETCH,
    ASPECT_16_9_STRETCH,
    ASPECT_4_3_CROP,
    ASPECT_16_9_CROP,
    ASPECT_21_9,
    ASPECT_COUNT,
    MODE_COUNT = 6,
    VSYNC_COUNT = 3
};
static const char *const g_aspectNames[ASPECT_COUNT] = {"ORIGINAL", "4:3", "16:9", "4:3_LETTERBOX", "4:3_STRETCH", "16:9_STRETCH", "4:3_CROP", "16:9_CROP", "21:9"};
static const char *const g_modeNames[MODE_COUNT] = {"WINDOW", "WINDOW_STRETCH", "FULLSCREEN", "FULLSCREEN_STRETCH", "BORDERLESS", "BORDERLESS_STRETCH"};
static const char *const g_vsyncNames[VSYNC_COUNT] = {"GAME", "ON", "OFF"};

static struct
{
    int open, wasFocused;
    const WlGameOption *options;
    int count;
    char values[PICKER_OPTIONS][WL_OPTION_VALUE_SIZE];
    int network[PICKER_OPTIONS]; // 1: kept in [Network] (wl_network_option)
    wchar_t file[MAX_PATH], own[MAX_PATH], section[80];
    char title[300], fileShown[MAX_PATH * 3], status[MAX_PATH * 3 + 128];
    int wide; // a wide picture (wl_game_options_wide): 21:9 and the sizes wider than 16:9 offered, as the menu does
    // [Display]
    int aspect, mode, cropPosition, cropBarrel, barrelCenter, barrelRadius, showFrame, keepActive, vsync, width, height, gdi;
    // [Input], [Outputs]
    bool buttonsFromOne, keyboardBackground, outputs;
    int outputsWindows; // OUTPUTS_MODE
    char game[64];      // its short name
    // controls.ini: [Config] but the force feedback's, the bindings of [Common] and [Driving]
    int controlsFound, padsOpen; // padsOpen: the controllers read for the bindings (pads.h)
    IniRow config[32], bindings[2][PICKER_ROWS];
    int configCount, bindingCount[2];
    int ffbStrength, ffbInvert;
    char ffbDevice[128];
    int ffbStrengthWas, ffbInvertWas;
    char ffbDeviceWas[128];
} g_opt;

static const char *const g_bindingSections[2] = {"Common", "Driving"};

static const WlGameOption *options_of(const Entry *e, int *count)
{
    *count = 0;
    const char *id = wl_game_options_table_of(e->game->name, e->game->version);
    return id ? wl_game_options_table(id, count) : NULL;
}

static void ini_get(const wchar_t *file, const char *section, const char *key, const char *def, char *out, size_t size)
{
    wchar_t s[80], k[64], d[256], v[WL_OPTION_VALUE_SIZE];
    wide(section, s, 80);
    wide(key, k, 64);
    wide(def, d, 256);
    GetPrivateProfileStringW(s, k, d, v, WL_OPTION_VALUE_SIZE, file);
    wl_utf8(v, out, size);
}

static int ini_int(const wchar_t *file, const char *section, const char *key, int def)
{
    char v[64], *end;
    ini_get(file, section, key, "", v, sizeof v);
    long n = strtol(v, &end, 10);
    return end != v ? (int)n : def;
}

static int ini_put(const wchar_t *file, const char *section, const char *key, const char *value)
{
    wchar_t s[80], k[64], v[1024]; // as long as a binding's row (IniRow)
    wide(section, s, 80);
    wide(key, k, 64);
    wide(value, v, 1024);
    return WritePrivateProfileStringW(s, k, v, file) != 0;
}

static int name_index(const char *const *names, int count, const char *value, int def)
{
    for (int i = 0; i < count; i++)
        if (!_stricmp(names[i], value))
            return i;
    return def;
}

static int clamp_int(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

// A section's "key = value" lines, comments left out
static int ini_rows(const wchar_t *file, const char *section, IniRow *rows, int max)
{
    static wchar_t all[32768];
    wchar_t s[64];
    wide(section, s, 64);
    if (!GetPrivateProfileSectionW(s, all, sizeof all / sizeof all[0], file))
        return 0;
    int count = 0;
    for (const wchar_t *p = all; *p && count < max; p += wcslen(p) + 1)
    {
        const wchar_t *eq = wcschr(p, L'=');
        if (!eq || *p == L'#' || *p == L';')
            continue;
        wchar_t key[64], value[1024];
        int len = (int)(eq - p);
        while (len && iswspace(p[len - 1]))
            len--;
        if (!len || len >= 64)
            continue;
        wcsncpy_s(key, 64, p, len);
        const wchar_t *v = eq + 1;
        while (iswspace(*v))
            v++;
        wcsncpy_s(value, 1024, v, _TRUNCATE);
        for (size_t n = wcslen(value); n && iswspace(value[n - 1]);)
            value[--n] = 0;
        wl_utf8(key, rows[count].key, sizeof rows[count].key);
        wl_utf8(value, rows[count].value, sizeof rows[count].value);
        memcpy(rows[count].was, rows[count].value, sizeof rows[count].was);
        count++;
    }
    return count;
}

// A section's bindings as the game uses them: its own ([Driving.<short name>]) in place of the others'
static int binding_rows(const char *section, IniRow *rows, int max)
{
    int count = ini_rows(g_controls, section, rows, max);
    for (int i = 0; i < count; i++)
    {
        wchar_t v[1024];
        if (!wl_ctl_own_value(g_controls, section, g_opt.game, rows[i].key, v, 1024))
            continue;
        wl_utf8(v, rows[i].value, sizeof rows[i].value);
        memcpy(rows[i].was, rows[i].value, sizeof rows[i].was);
    }
    return count;
}

static void options_file_shown(void)
{
    const wchar_t *base = wcsrchr(g_opt.file, L'\\');
    wl_utf8(base ? base + 1 : g_opt.file, g_opt.fileShown, sizeof g_opt.fileShown);
}

static void options_open(const Entry *e)
{
    if (e->missing)
        return;
    memset(&g_opt, 0, sizeof g_opt);
    g_opt.options = options_of(e, &g_opt.count);
    if (g_opt.count > PICKER_OPTIONS)
        g_opt.count = PICKER_OPTIONS;
    snprintf(g_opt.title, sizeof g_opt.title, "%s", e->title);
    swprintf(g_opt.section, 80, L"Game.%S", e->game->name);
    snprintf(g_opt.game, sizeof g_opt.game, "%s", e->game->name);
    own_ini(e, g_opt.own);
    wcscpy_s(g_opt.file, MAX_PATH, GetFileAttributesW(g_opt.own) != INVALID_FILE_ATTRIBUTES ? g_opt.own : g_ini);
    options_file_shown();
    const wchar_t *f = g_opt.file;
    char section[96];
    wl_utf8(g_opt.section, section, sizeof section);
    for (int i = 0; i < g_opt.count; i++)
    {
        char read[WL_OPTION_VALUE_SIZE * 3];
        ini_get(f, section, g_opt.options[i].key, "", read, sizeof read);
        g_opt.network[i] = wl_network_option(g_opt.options[i].key) && !read[0]; // the game's section has none
        if (g_opt.network[i])
            ini_get(f, "Network", g_opt.options[i].key, "", read, sizeof read);
        wl_game_option_normalize(&g_opt.options[i], read, g_opt.values[i], WL_OPTION_VALUE_SIZE);
    }
    g_opt.wide = wl_game_options_wide(g_opt.options);
    // As display.cpp reads them
    char v[64];
    ini_get(f, "Display", "ASPECT_RATIO", "ORIGINAL", v, sizeof v);
    g_opt.aspect = name_index(g_aspectNames, ASPECT_COUNT, v, ASPECT_ORIGINAL);
    ini_get(f, "Display", "DISPLAY_MODE", "WINDOW", v, sizeof v);
    g_opt.mode = name_index(g_modeNames, MODE_COUNT, v, 0);
    g_opt.cropPosition = clamp_int(ini_int(f, "Display", "CROP_POSITION", 0), -100, 100);
    ini_get(f, "Display", "CROP_BARREL", "", v, sizeof v);
    g_opt.cropBarrel = wl_parse_bool(v, 0);
    g_opt.barrelCenter = clamp_int(ini_int(f, "Display", "BARREL_CENTER", 60), 0, 100);
    g_opt.barrelRadius = clamp_int(ini_int(f, "Display", "BARREL_RADIUS", 50), 1, 1000);
    ini_get(f, "Display", "PRESENT", "DIRECT", v, sizeof v);
    g_opt.gdi = !_stricmp(v, "GDI");
    ini_get(f, "Display", "SHOW_FRAME", "", v, sizeof v);
    g_opt.showFrame = wl_parse_bool(v, 0);
    ini_get(f, "Display", "KEEP_ACTIVE", "", v, sizeof v);
    g_opt.keepActive = wl_parse_bool(v, 1);
    ini_get(f, "Display", "VSYNC", "GAME", v, sizeof v);
    g_opt.vsync = name_index(g_vsyncNames, VSYNC_COUNT, v, 0);
    g_opt.width = ini_int(f, "Display", "WIDTH", 0);
    g_opt.height = ini_int(f, "Display", "HEIGHT", 0);
    if (g_opt.width <= 0 || g_opt.height <= 0)
        g_opt.width = g_opt.height = 0;
    ini_get(f, "Input", "BUTTONS_FROM_ONE", "", v, sizeof v);
    g_opt.buttonsFromOne = wl_parse_bool(v, 1) != 0;
    ini_get(f, "Input", "KEYBOARD_BACKGROUND", "", v, sizeof v);
    g_opt.keyboardBackground = wl_parse_bool(v, 0) != 0;
    ini_get(f, "Outputs", "OUTPUTS_NETWORK", "", v, sizeof v);
    g_opt.outputs = wl_parse_bool(v, 0) != 0;
    ini_get(f, "Outputs", "OUTPUTS_MODE", "NETWORK", v, sizeof v);
    g_opt.outputsWindows = !_stricmp(v, "WINDOWS");
    // controls.ini, as controls.cpp reads it
    g_opt.controlsFound = GetFileAttributesW(g_controls) != INVALID_FILE_ATTRIBUTES;
    if (g_opt.controlsFound)
    {
        static IniRow all[48];
        int n = ini_rows(g_controls, "Config", all, 48);
        for (int i = 0; i < n && g_opt.configCount < 32; i++)
            if (_strnicmp(all[i].key, "FFB_", 4))
                g_opt.config[g_opt.configCount++] = all[i];
        for (int s = 0; s < 2; s++)
            g_opt.bindingCount[s] = binding_rows(g_bindingSections[s], g_opt.bindings[s], PICKER_ROWS);
    }
    g_opt.ffbStrength = g_opt.ffbStrengthWas = clamp_int(ini_int(g_controls, "Config", "FFB_Strength", 100), 0, 200);
    g_opt.ffbInvert = g_opt.ffbInvertWas = ini_int(g_controls, "Config", "FFB_Invert", 0) != 0;
    ini_get(g_controls, "Config", "FFB_Device", "AUTO", g_opt.ffbDevice, sizeof g_opt.ffbDevice);
    if (!g_opt.ffbDevice[0])
        snprintf(g_opt.ffbDevice, sizeof g_opt.ffbDevice, "AUTO");
    memcpy(g_opt.ffbDeviceWas, g_opt.ffbDevice, sizeof g_opt.ffbDeviceWas);
    g_opt.open = 1;
}

static void options_save(int forGame)
{
    if (g_iniReadOnly)
    {
        snprintf(g_opt.status, sizeof g_opt.status, "%s", wl_tr("Rien n'est sauvegardé : le dossier d'écriture ne peut pas être écrit"));
        return;
    }
    // The game's own file: a copy of the file read the first time, then read in its place and the
    // file the next saves go to
    if (forGame && _wcsicmp(g_opt.file, g_opt.own))
    {
        if (GetFileAttributesW(g_opt.own) == INVALID_FILE_ATTRIBUTES && GetFileAttributesW(g_opt.file) != INVALID_FILE_ATTRIBUTES &&
            !CopyFileW(g_opt.file, g_opt.own, TRUE))
        {
            char own[MAX_PATH * 3];
            wl_utf8(g_opt.own, own, sizeof own);
            snprintf(g_opt.status, sizeof g_opt.status, wl_tr("Impossible d'écrire %s"), own);
            return;
        }
        wcscpy_s(g_opt.file, MAX_PATH, g_opt.own);
        options_file_shown();
    }
    const wchar_t *f = g_opt.file;
    char n[16];
    int ok = ini_put(f, "Display", "ASPECT_RATIO", g_aspectNames[g_opt.aspect]);
    snprintf(n, sizeof n, "%d", g_opt.cropPosition);
    ok &= ini_put(f, "Display", "CROP_POSITION", n);
    ok &= ini_put(f, "Display", "CROP_BARREL", g_opt.cropBarrel ? "true" : "false");
    snprintf(n, sizeof n, "%d", g_opt.barrelCenter);
    ok &= ini_put(f, "Display", "BARREL_CENTER", n);
    snprintf(n, sizeof n, "%d", g_opt.barrelRadius);
    ok &= ini_put(f, "Display", "BARREL_RADIUS", n);
    ok &= ini_put(f, "Display", "DISPLAY_MODE", g_modeNames[g_opt.mode]);
    ok &= ini_put(f, "Display", "SHOW_FRAME", g_opt.showFrame ? "true" : "false");
    ok &= ini_put(f, "Display", "KEEP_ACTIVE", g_opt.keepActive ? "true" : "false");
    ok &= ini_put(f, "Display", "VSYNC", g_vsyncNames[g_opt.vsync]);
    snprintf(n, sizeof n, "%d", g_opt.width);
    ok &= ini_put(f, "Display", "WIDTH", g_opt.width > 0 ? n : "AUTO");
    snprintf(n, sizeof n, "%d", g_opt.height);
    ok &= ini_put(f, "Display", "HEIGHT", g_opt.height > 0 ? n : "AUTO");
    ok &= ini_put(f, "Input", "BUTTONS_FROM_ONE", g_opt.buttonsFromOne ? "true" : "false");
    ok &= ini_put(f, "Input", "KEYBOARD_BACKGROUND", g_opt.keyboardBackground ? "true" : "false");
    ok &= ini_put(f, "Outputs", "OUTPUTS_NETWORK", g_opt.outputs ? "true" : "false");
    ok &= ini_put(f, "Outputs", "OUTPUTS_MODE", g_opt.outputsWindows ? "WINDOWS" : "NETWORK");
    char section[96];
    wl_utf8(g_opt.section, section, sizeof section);
    for (int i = 0; i < g_opt.count; i++)
        ok &= ini_put(f, g_opt.network[i] ? "Network" : section, g_opt.options[i].key, g_opt.values[i]);
    // controls.ini: only what was changed (a missing file is made by the game's first start, with its
    // comments)
    int controlsOk = 1;
    for (int i = 0; i < g_opt.configCount; i++)
        if (strcmp(g_opt.config[i].value, g_opt.config[i].was))
            controlsOk &= ini_put(g_controls, "Config", g_opt.config[i].key, g_opt.config[i].value);
    for (int s = 0; s < 2; s++)
        for (int i = 0; i < g_opt.bindingCount[s]; i++)
            if (strcmp(g_opt.bindings[s][i].value, g_opt.bindings[s][i].was))
            {
                int own;
                controlsOk &= wl_ctl_write_row(g_controls, g_bindingSections[s], g_opt.game, g_opt.bindings[s][i].key, g_opt.bindings[s][i].value, &own);
            }
    if (g_opt.ffbStrength != g_opt.ffbStrengthWas)
    {
        snprintf(n, sizeof n, "%d", g_opt.ffbStrength);
        controlsOk &= ini_put(g_controls, "Config", "FFB_Strength", n);
    }
    if (g_opt.ffbInvert != g_opt.ffbInvertWas)
        controlsOk &= ini_put(g_controls, "Config", "FFB_Invert", g_opt.ffbInvert ? "1" : "0");
    if (strcmp(g_opt.ffbDevice, g_opt.ffbDeviceWas))
        controlsOk &= ini_put(g_controls, "Config", "FFB_Device", g_opt.ffbDevice[0] ? g_opt.ffbDevice : "AUTO");
    wlbind::g_rowsRead = 0; // the bindings' page reads controls.ini again
    if (controlsOk)
    {
        for (int i = 0; i < g_opt.configCount; i++)
            memcpy(g_opt.config[i].was, g_opt.config[i].value, sizeof g_opt.config[i].was);
        for (int s = 0; s < 2; s++)
            for (int i = 0; i < g_opt.bindingCount[s]; i++)
                memcpy(g_opt.bindings[s][i].was, g_opt.bindings[s][i].value, sizeof g_opt.bindings[s][i].was);
        g_opt.ffbStrengthWas = g_opt.ffbStrength;
        g_opt.ffbInvertWas = g_opt.ffbInvert;
        memcpy(g_opt.ffbDeviceWas, g_opt.ffbDevice, sizeof g_opt.ffbDeviceWas);
    }
    else if (ok)
    {
        char controls[MAX_PATH * 3];
        wl_utf8(g_controls, controls, sizeof controls);
        snprintf(g_opt.status, sizeof g_opt.status, wl_tr("Impossible d'écrire %s"), controls);
        return;
    }
    snprintf(g_opt.status, sizeof g_opt.status,
             ok ? (forGame ? wl_tr("Enregistré dans %s (ce jeu seulement)") : wl_tr("Enregistré dans %s : pris au prochain lancement du jeu"))
                : wl_tr("Impossible d'écrire %s"),
             g_opt.fileShown);
}

// A list's width beside its name, as the menu's: more of the line on a narrow screen
static float list_width(void)
{
    float room = ImGui::GetContentRegionAvail().x;
    return room * (room < ImGui::GetFontSize() * 30 ? 0.72f : 0.55f);
}

static void help_text(const char *text)
{
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("%s", text);
    ImGui::PopTextWrapPos();
}

// The menu's "Affichage", without what only the running game knows (its picture's size)
static void page_display(void)
{
    // linuxloader's seven choices (4:3_LETTERBOX shown as 4:3), the menu's texts; 21:9 for the games
    // with a wide picture
    static const int choices[] = {ASPECT_ORIGINAL,     ASPECT_4_3,      ASPECT_16_9,      ASPECT_4_3_STRETCH,
                                  ASPECT_16_9_STRETCH, ASPECT_4_3_CROP, ASPECT_16_9_CROP, ASPECT_21_9};
    static const char *aspectTexts[] = {WL_N("Original"),   WL_N("4:3 bandes noires"), WL_N("16:9 bandes noires"), WL_N("4:3 étiré"),
                                        WL_N("16:9 étiré"), WL_N("4:3 recadré"),       WL_N("16:9 recadré"),       WL_N("21:9")};
    static const char *modeTexts[MODE_COUNT] = {WL_N("Fenêtre (pixels carrés)"),           WL_N("Fenêtre étirée"),
                                                WL_N("Plein écran"),                       WL_N("Plein écran étiré"),
                                                WL_N("Plein écran fenêtré (sans bordure)"), WL_N("Plein écran fenêtré étiré")};
    const int aspectCount = (int)(sizeof aspectTexts / sizeof aspectTexts[0]) - !g_opt.wide;
    const char *aspects[sizeof aspectTexts / sizeof aspectTexts[0]], *modes[MODE_COUNT];
    for (int i = 0; i < aspectCount; i++)
        aspects[i] = wl_tr(aspectTexts[i]);
    for (int i = 0; i < MODE_COUNT; i++)
        modes[i] = wl_tr(modeTexts[i]);
    static const int sizes[][2] = {{0, 0},      {640, 480},   {800, 600},   {1024, 768},  {1280, 720},  {1280, 1024},
                                   {1360, 768},  {1366, 768},  {1600, 900},  {1600, 1200}, {1920, 1080}, {1920, 1440},
                                   {2560, 1080}, {2560, 1440}, {3440, 1440}, {3840, 2160}, {5120, 2160}};
    int choice = 0;
    for (int i = 0; i < aspectCount; i++)
        if (choices[i] == (g_opt.aspect == ASPECT_4_3_LETTERBOX ? ASPECT_4_3 : g_opt.aspect))
            choice = i;
    ImGui::SetNextItemWidth(list_width());
    if (ImGui::Combo(wl_tr("Rapport d'aspect"), &choice, aspects, aspectCount))
        g_opt.aspect = choices[choice];
    if (g_opt.aspect == ASPECT_4_3_CROP || g_opt.aspect == ASPECT_16_9_CROP)
    {
        bool bend = g_opt.cropBarrel != 0;
        ImGui::SetNextItemWidth(list_width());
        ImGui::SliderInt(wl_tr("Position du recadrage"), &g_opt.cropPosition, -100, 100);
        ImGui::TextDisabled("%s", wl_tr("-100 : à gauche ou en haut, 0 : au milieu, 100 : à droite ou en bas."));
        if (ImGui::Checkbox(wl_tr("Courber les parties coupées sur les bords"), &bend))
            g_opt.cropBarrel = bend;
        if (bend)
        {
            ImGui::SetNextItemWidth(list_width());
            ImGui::SliderInt(wl_tr("Milieu non déformé"), &g_opt.barrelCenter, 0, 100, "%d %%");
            ImGui::SetNextItemWidth(list_width());
            ImGui::SliderInt(wl_tr("Rayon de courbure"), &g_opt.barrelRadius, 10, 300, "%d %%");
            help_text(wl_tr("Toute l'image reste visible : le milieu (en pourcentage du cadre) tel que recadré, les parties que le recadrage "
                            "couperait resserrées sur les bords comme sur un cylindre vu de face. Un petit rayon courbe fort au "
                            "bord, un grand resserre uniformément."));
            if (!g_opt.gdi)
                help_text(wl_tr("Courbure seulement quand windowsloader recopie l'image (PRESENT = GDI) : ici l'image est seulement "
                                "recadrée."));
        }
    }
    help_text(wl_tr("Original : la forme de la résolution de rendu du jeu. Bandes noires : la forme du cadre, l'image entière "
                    "dedans à sa forme. Étiré : l'image remplit le cadre, déformée. Recadré : l'image remplit le cadre à sa "
                    "forme, coupée sur les côtés (ou en haut et en bas)."));
    if (g_opt.wide)
        help_text(wl_tr("Ce jeu en 16:9 et 21:9 : sa course en largeur, plus de vue sur les côtés et le HUD aux bords ; ses menus "
                        "à sa forme au milieu. Au prochain lancement, à la résolution interne (celle de l'écran sans elle), "
                        "21:9 à la forme de l'écran quand il est plus large."));
    ImGui::SetNextItemWidth(list_width());
    ImGui::Combo(wl_tr("Mode d'affichage"), &g_opt.mode, modes, MODE_COUNT);
    help_text(wl_tr("Plein écran : l'écran passe à la taille de l'image du jeu. Plein écran fenêtré : une fenêtre sans "
                    "bordure couvre l'écran, à la résolution du bureau. F11 ou Alt+Entrée : fenêtre / plein écran."));
    bool showFrame = g_opt.showFrame != 0;
    if (ImGui::Checkbox(wl_tr("Numéro de l'image dans la barre de titre"), &showFrame))
        g_opt.showFrame = showFrame;
    help_text(wl_tr("À côté des images par seconde : un jeu bloqué n'affiche plus d'images, son numéro ne change plus."));
    bool keepActive = g_opt.keepActive != 0;
    if (ImGui::Checkbox(wl_tr("Le jeu continue quand une autre fenêtre passe devant"), &keepActive))
        g_opt.keepActive = keepActive;
    help_text(wl_tr("Le jeu n'apprend pas que sa fenêtre a perdu la main, comme sur une borne. Décoché : certains jeux "
                    "(Sega Rally 3, Battle Gear 4) se mettent en pause jusqu'à un clic sur leur fenêtre."));
    const char *vsyncs[VSYNC_COUNT] = {wl_tr("Celle du jeu"), wl_tr("Toujours"), wl_tr("Jamais")};
    ImGui::SetNextItemWidth(list_width());
    ImGui::Combo(wl_tr("Synchronisation verticale"), &g_opt.vsync, vsyncs, VSYNC_COUNT);
    help_text(wl_tr("Toujours : chaque image attend le rafraîchissement de l'écran, même si le jeu n'en demande pas (plus "
                    "de déchirure, un jeu trop rapide tenu au rythme de l'écran). Direct3D 11 aussitôt, Direct3D 9 au "
                    "prochain lancement. Gardé par « Sauvegarder » (VSYNC)."));
    ImGui::Spacing();

    char saved[32];
    snprintf(saved, sizeof saved, "%s", wl_tr("Native"));
    if (g_opt.width > 0)
        snprintf(saved, sizeof saved, "%dx%d", g_opt.width, g_opt.height);
    ImGui::SetNextItemWidth(list_width());
    if (ImGui::BeginCombo(wl_tr("Résolution interne"), saved))
    {
        for (int i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++)
        {
            char name[32];
            if (sizes[i][0])
                snprintf(name, sizeof name, "%dx%d", sizes[i][0], sizes[i][1]);
            else
                snprintf(name, sizeof name, "%s", wl_tr("Native"));
            // wider than 16:9: only for the games whose wide picture was tested (wl_game_options_wide)
            const bool ultraWide = sizes[i][0] * 9 > sizes[i][1] * 16 * 101 / 100;
            if (ImGui::Selectable(name, sizes[i][0] == g_opt.width && sizes[i][1] == g_opt.height,
                                  ultraWide && !g_opt.wide ? ImGuiSelectableFlags_Disabled : 0))
            {
                g_opt.width = sizes[i][0];
                g_opt.height = sizes[i][1];
            }
            if (ultraWide && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s", g_opt.wide ? wl_tr("Avec le rapport d'aspect 21:9 : la course à cette largeur.")
                                                   : wl_tr("Pas d'image plus large que 16:9 pour ce jeu."));
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("%s", wl_tr("Taille de calcul et de rendu du jeu, avant l'aspect et le mode.\nPrise en compte au prochain lancement."));
    help_text(wl_tr("Prise en compte seulement par les jeux dont le module sait la changer (voir GAMES.md) ; les autres gardent la leur."));
    ImGui::TextDisabled("%s", wl_tr("Gardé par « Sauvegarder » dans [Display] du fichier de réglages."));
}

// A game's force feedback options (FFB_...): on the force feedback page, as in the menu
static int ffb_option(const WlGameOption *o)
{
    return !_strnicmp(o->key, "FFB_", 4);
}

static void game_option_row(int i);

// The menu's "Options du jeu"; the boards (its serial ports) only in the game's menu, the ports
// being known once its module runs
static void page_game_options(void)
{
    char section[96];
    wl_utf8(g_opt.section, section, sizeof section);
    ImGui::TextDisabled(wl_tr("[%s] de %s, pour ce jeu seulement"), section, g_opt.fileShown);
    ImGui::Separator();
    if (!g_opt.count)
        ImGui::TextUnformatted(wl_tr("Aucune option pour ce jeu."));
    for (int i = 0; i < g_opt.count; i++)
        if (!ffb_option(&g_opt.options[i]) && !wl_controls_option(g_opt.options[i].key))
            game_option_row(i);
    ImGui::Spacing();
    help_text(wl_tr("Les cartes (émulées ou une vraie carte sur un port série du PC) se choisissent dans le menu Tab du jeu : ses ports "
                    "ne sont connus qu'une fois le jeu lancé."));
}

// A game option's row (the game options page's, the force feedback page's)
static void game_option_row(int i)
{
    {
        const WlGameOption *o = &g_opt.options[i];
        ImGui::PushID(i);
        if (wl_game_option_widget(o, g_opt.values[i], NULL))
            g_opt.status[0] = 0;
        // Its name and value whole under the mouse (a list's box or its name cut on a narrow screen)
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        {
            const char *shown = g_opt.values[i];
            for (const WlOptionChoice *c = o->type == WL_OPTION_CHOICE ? o->choices : NULL; c && c->value; c++)
                if (!_stricmp(c->value, g_opt.values[i]))
                    shown = wl_tr(c->label);
            hover_text(wl_tr(o->label), shown);
        }
        if (o->help)
        {
            ImGui::Indent();
            help_text(wl_tr(o->help));
            ImGui::Unindent();
        }
        ImGui::Spacing();
        ImGui::PopID();
    }
}

// A section's bindings or values as text fields, their keys beside them
static void rows_table(const char *id, IniRow *rows, int count)
{
    if (!count || !ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg))
        return;
    ImGui::TableSetupColumn("##key", ImGuiTableColumnFlags_WidthStretch, 0.4f);
    ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthStretch, 0.6f);
    for (int i = 0; i < count; i++)
    {
        ImGui::PushID(i);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(rows[i].key);
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputText("##v", rows[i].value, sizeof rows[i].value))
            g_opt.status[0] = 0;
        ImGui::PopID();
    }
    ImGui::EndTable();
}

// The bindings written by pressing (bindui.cpp, at once): the text fields not typed in take them
static void bindings_written(void)
{
    for (int s = 0; s < 2; s++)
    {
        static IniRow fresh[PICKER_ROWS];
        int n = binding_rows(g_bindingSections[s], fresh, PICKER_ROWS);
        for (int k = 0; k < n; k++)
        {
            int i = 0;
            while (i < g_opt.bindingCount[s] && _stricmp(g_opt.bindings[s][i].key, fresh[k].key))
                i++;
            if (i == g_opt.bindingCount[s] && i < PICKER_ROWS)
                g_opt.bindings[s][g_opt.bindingCount[s]++] = fresh[k];
            else if (i < g_opt.bindingCount[s] && !strcmp(g_opt.bindings[s][i].value, g_opt.bindings[s][i].was))
                g_opt.bindings[s][i] = fresh[k];
        }
    }
}

// bindui.cpp's host: the button numbers as the box shows them, saved or not
static int buttons_from_one(void)
{
    return g_opt.buttonsFromOne;
}

// The menu's "Contrôles", from controls.ini: its devices and their bindings by pressing (bindui.cpp,
// the menu's own page, the controllers read by pads.cpp), then the options and the bindings as text
static void page_controls(void)
{
    if (g_opt.controlsFound)
    {
        if (!g_opt.padsOpen)
        {
            wl_pads_open(g_controls, g_opt.game, (HWND)ImGui::GetMainViewport()->PlatformHandleRaw, g_iniReadOnly);
            g_opt.padsOpen = 1;
            wlbind::g_rowsRead = 0;
        }
        wlbind::g_host.input_for_key = NULL; // no game's input table: the rows of every game
        wlbind::g_host.buttons_from_one = buttons_from_one;
        if (!wlbind::g_rowsRead)
            wlbind::read_rows();
        if (wl_pads_written())
            bindings_written();
        ImGui::SeparatorText(wl_tr("Périphériques"));
        WlControlDevice devices[16];
        wlbind::devices_table(devices, 16);
        help_text(wl_tr("« Lier » : les actions de chaque périphérique assignées en appuyant sur la touche, le bouton ou l'axe, "
                        "écrites aussitôt dans controls.ini. Les numéros JOY sont ceux du jeu : les manettes de [ControllerGUIDs], "
                        "puis les autres dans l'ordre de Windows."));
        wlbind::mapping_page();
    }
    ImGui::SeparatorText(wl_tr("Options"));
    if (ImGui::Checkbox(wl_tr("Numéroter les boutons à partir de 1 (comme Windows et vJoy)"), &g_opt.buttonsFromOne))
    {
        g_opt.status[0] = 0;
        wlbind::g_rowsRead = 0;
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", wl_tr("controls.ini garde les numéros de SDL, qui commencent à 0 : « Bouton 1 » y est JOY0_BUTTON_0."));
    if (ImGui::Checkbox(wl_tr("Lire le clavier en arrière-plan"), &g_opt.keyboardBackground))
        g_opt.status[0] = 0;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", wl_tr("Les touches (Échap d'ExitGame comprise) lues même quand la fenêtre d'un autre programme est devant, "
                                      "comme les manettes le sont toujours."));
    // The game's options about its controls (gameoptions.h: FIRST_GEAR), saved with the others
    for (int i = 0; i < g_opt.count; i++)
        if (wl_controls_option(g_opt.options[i].key))
            game_option_row(i);
    if (!g_opt.controlsFound)
    {
        ImGui::Spacing();
        help_text(wl_tr("controls.ini n'existe pas encore : il est écrit au premier lancement d'un jeu, avec ses valeurs par défaut."));
        return;
    }
    ImGui::SeparatorText(wl_tr("Zones mortes et options"));
    for (int i = 0; i < g_opt.configCount; i++)
    {
        IniRow *row = &g_opt.config[i];
        size_t len = strlen(row->key);
        int deadZone = len > 9 && !_stricmp(row->key + len - 9, "_DeadZone");
        int toggle = len > 7 && !_stricmp(row->key + len - 7, "_Toggle");
        char label[96];
        snprintf(label, sizeof label, "%s##config%d", row->key, i);
        ImGui::SetNextItemWidth(list_width());
        if (deadZone)
        {
            int value = atoi(row->value);
            if (ImGui::SliderInt(label, &value, 0, 16000))
                snprintf(row->value, sizeof row->value, "%d", value);
        }
        else if (toggle)
        {
            bool value = atoi(row->value) != 0;
            if (ImGui::Checkbox(label, &value))
                snprintf(row->value, sizeof row->value, "%d", value ? 1 : 0);
        }
        else if (strchr(row->value, '.'))
        {
            float value = (float)atof(row->value);
            if (ImGui::InputFloat(label, &value, 0.05f, 0.1f, "%.2f"))
                snprintf(row->value, sizeof row->value, "%.2f", value);
        }
        else
        {
            int value = atoi(row->value);
            if (ImGui::InputInt(label, &value))
                snprintf(row->value, sizeof row->value, "%d", value);
        }
    }
    ImGui::SeparatorText(wl_tr("Assignations"));
    help_text(wl_tr("Les entrées de chaque action, séparées par des virgules, dans la syntaxe expliquée en tête de controls.ini "
                    "(KEY_A, JOY0_BUTTON_0, JOY0_AXIS_0...), écrites par « Sauvegarder »."));
    for (int s = 0; s < 2; s++)
    {
        ImGui::PushID(s);
        ImGui::TextDisabled("[%s]", g_bindingSections[s]);
        rows_table("##bindings", g_opt.bindings[s], g_opt.bindingCount[s]);
        ImGui::PopID();
    }
}

// The menu's "Retour de force", from controls.ini's [Config]
static void page_ffb(void)
{
    if (ImGui::SliderInt(wl_tr("Force"), &g_opt.ffbStrength, 0, 200, "%d %%"))
        g_opt.status[0] = 0;
    bool invert = g_opt.ffbInvert != 0;
    if (ImGui::Checkbox(wl_tr("Inverser le sens"), &invert))
    {
        g_opt.ffbInvert = invert;
        g_opt.status[0] = 0;
    }
    ImGui::SetNextItemWidth(list_width());
    if (ImGui::InputText(wl_tr("Dispositif de retour de force"), g_opt.ffbDevice, sizeof g_opt.ffbDevice))
        g_opt.status[0] = 0;
    help_text(wl_tr("AUTO : le volant du joueur 1, sinon le premier dispositif à retour de force ; sinon le nom du dispositif tel que Windows le donne (« vJoy Device »)."));
    ImGui::Spacing();
    ImGui::TextDisabled("%s", wl_tr("Réglages enregistrés dans [Config] de controls.ini (FFB_Device, FFB_Strength, FFB_Invert)."));
    // The game's own (its module's: the physics force feedback), kept with its options
    int shown = 0;
    for (int i = 0; i < g_opt.count; i++)
        if (ffb_option(&g_opt.options[i]))
        {
            if (!shown++)
            {
                ImGui::Spacing();
                ImGui::SeparatorText(wl_tr("Ce jeu"));
            }
            game_option_row(i);
        }
    if (shown)
        ImGui::TextDisabled("%s", wl_tr("Gardé avec les options du jeu (« Sauvegarder » ou « Sauvegarder pour ce jeu »)."));
}

// The menu's "Sorties réseau": the server's switch, the values being the running game's
static void page_outputs(void)
{
    if (ImGui::Checkbox(wl_tr("Envoyer les sorties (OUTPUTS_NETWORK)"), &g_opt.outputs))
        g_opt.status[0] = 0;
    const char *modes[] = {wl_tr("Réseau (TCP/UDP)"), wl_tr("Windows (messages de fenêtre MAME)")};
    ImGui::SetNextItemWidth(list_width());
    if (ImGui::Combo(wl_tr("Sorties envoyées par (OUTPUTS_MODE)"), &g_opt.outputsWindows, modes, 2))
        g_opt.status[0] = 0;
    help_text(wl_tr("Windows : les sorties comme la version Windows de MAME les envoie, pour les outils plus anciens qui ne "
                    "lisent que celles-là (MAMEHooker...). L'un ou l'autre, pas les deux."));
    if (!g_opt.outputsWindows)
        help_text(wl_tr("Lignes « nom = valeur » terminées par \\r, comme MAME (BackForceFeeder, MAMEHooker)."));
}

static void page_about(void)
{
    ImGui::Text(wl_tr("windowsloader %s %s (%d bits)"), WL_BUILD_VERSION, WL_EDITION, (int)sizeof(void *) * 8);
    ImGui::TextUnformatted(wl_tr("Benjamin Maurin - njz3, licence GPL v3."));
    ImGui::Spacing();
    ImGui::TextUnformatted(wl_tr("Avec :"));
    ImGui::BulletText("Dear ImGui, Omar Cornut (MIT)");
    ImGui::BulletText("%s", wl_tr("MinHook, Tsuda Kageyu (BSD 2 clauses)"));
    ImGui::BulletText("SDL3 (zlib)");
    ImGui::Spacing();
    ImGui::TextDisabled("%s", wl_tr("Conventions de linuxloader : controls.ini, menu Tab, mode agent."));
}

// The settings' window over the picker; 1 while it is open
static int options_draw(void)
{
    ImGuiIO &io = ImGui::GetIO();
    if (!g_opt.open)
    {
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad; // closed with a capture's button still held
        return 0;
    }
    if (!ImGui::IsPopupOpen("###options"))
        ImGui::OpenPopup("###options");
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x * 0.85f, io.DisplaySize.y * 0.9f));
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    char name[400];
    snprintf(name, sizeof name, "%s — %s###options", wl_tr("Options du jeu"), g_opt.title);
    if (!ImGui::BeginPopupModal(name, NULL, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings))
        return 1;
    wl_pads_update();
    // A capture going on: the gamepad's buttons are its, not the buttons' of the window, until the
    // one it took is let go
    if (wlbind::g_captureKeys)
        io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
    else if ((io.ConfigFlags & ImGuiConfigFlags_NavEnableGamepad) || !wl_pads_buttons_held())
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    char where[MAX_PATH * 4];
    snprintf(where, sizeof where, wl_tr("Réglages : %s"), g_opt.fileShown);
    int whereCut = ImGui::CalcTextSize(where).x > ImGui::GetContentRegionAvail().x;
    ImGui::TextDisabled("%s", where);
    if (whereCut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        hover_text(NULL, where);
    float buttons = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y * 2;
    ImGui::BeginChild("pages", ImVec2(0, -buttons), ImGuiChildFlags_NavFlattened); // the keyboard and the gamepad go on to the buttons
    // The menu's pages and order, without "Jeu" (the running game's): each page's name in the
    // language shown, its ID the same in all
    if (ImGui::BeginTabBar("pages", ImGuiTabBarFlags_FittingPolicyScroll))
    {
        static const struct
        {
            const char *name, *id;
            void (*draw)(void);
        } pages[] = {
            {WL_N("Affichage"), "###display", page_display},       {WL_N("Options du jeu"), "###options", page_game_options},
            {WL_N("Contrôles"), "###controls", page_controls},     {WL_N("Retour de force"), "###ffb", page_ffb},
            {WL_N("Sorties réseau"), "###outputs", page_outputs}, {WL_N("À propos"), "###about", page_about},
        };
        for (int i = 0; i < (int)(sizeof pages / sizeof pages[0]); i++)
        {
            char tab[96];
            snprintf(tab, sizeof tab, "%s%s", wl_tr(pages[i].name), pages[i].id);
            if (ImGui::BeginTabItem(tab))
            {
                ImGui::BeginChild("page");
                ImGui::PushID(i);
                pages[i].draw();
                ImGui::PopID();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
    }
    ImGui::EndChild();
    ImGui::Separator();
    if (ImGui::Button(wl_tr("Sauvegarder")))
        options_save(0);
    ImGui::SameLine();
    if (ImGui::Button(wl_tr("Sauvegarder pour ce jeu")))
        options_save(1);
    ImGui::SameLine();
    int close = ImGui::Button(wl_tr("Fermer (Échap)"));
    if (g_opt.status[0])
    {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", g_opt.status);
    }
    // Escape, or the gamepad's B, unless a field is being typed in or a list was open (its Escape
    // closes the list alone)
    // (its own popups not counted: the bindings' page's Escape is not the window's)
    int focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_NoPopupHierarchy);
    if (focused && g_opt.wasFocused && !ImGui::IsAnyItemActive() &&
        (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)))
        close = 1;
    g_opt.wasFocused = focused;
    if (close)
    {
        wlbind::cancel_capture();
        wl_pads_close();
        g_opt.padsOpen = 0;
        g_opt.open = 0;
        g_focusSelected = 1;
        g_keysFrom = GetTickCount64() + 300; // the key that closed it is not the list's
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    return 1;
}

// What the frame asks for, done once it is shown: a scan in the middle of it would release the
// picture it still draws
enum
{
    ACT_NONE,
    ACT_PLAY,
    ACT_FOLDER, // Windows' folder dialog
    ACT_SETDIR, // the folder typed at the top
    ACT_RESCAN,
    ACT_MISSING // the missing games shown or hidden
};

// Returns 1 to quit
static int draw(int *selected, int *action)
{
    ImGuiIO &io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("##picker", NULL,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    char dir[MAX_PATH * 3];
    wl_utf8(g_gamesDir, dir, sizeof dir);
    ImGui::PushFont(NULL, ImGui::GetFontSize() * 1.5f);
    ImGui::Text("windowsloader");
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextDisabled("  ");
    ImGui::SameLine(0, 0);
    ImGui::TextDisabled(g_found > 1 ? wl_tr("%d jeux") : wl_tr("%d jeu"), g_found);

    // The games folder: typed in its field (Enter takes it, Escape gives the last one back) or
    // chosen in Windows' dialog; kept in [Launcher] GAMES_DIR
    static int typing;
    if (!typing)
        wl_utf8(g_gamesDir, g_dirEdit, sizeof g_dirEdit);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(wl_tr("Dossier des jeux"));
    ImGui::SameLine();
    const char *choose = wl_tr("Choisir...");
    ImGuiStyle &style = ImGui::GetStyle();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(choose).x - style.FramePadding.x * 2 - style.ItemSpacing.x);
    if (ImGui::InputText("##gamesdir", g_dirEdit, sizeof g_dirEdit, ImGuiInputTextFlags_EnterReturnsTrue))
        *action = ACT_SETDIR;
    typing = ImGui::IsItemActive();
    int fieldUsed = typing || ImGui::IsItemDeactivated(); // its keys (Enter, Escape, letters) are not the list's
    ImGui::SameLine();
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    if (ImGui::Button(choose))
        *action = ACT_FOLDER;
    ImGui::PopItemFlag();
    if (g_dirMissing)
        ImGui::TextColored(ImVec4(0.9f, 0.45f, 0.4f, 1), wl_tr("Dossier introuvable : les jeux restent ceux de %s"), dir);
    ImGui::Separator();

    // The table's games that are not in the games folder, greyed in the list: kept in [Launcher]
    // SHOW_MISSING_GAMES
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    if (ImGui::Checkbox(wl_tr("Afficher les jeux absents"), &g_showMissing))
    {
        if (!g_iniReadOnly)
            WritePrivateProfileStringW(L"Launcher", L"SHOW_MISSING_GAMES", g_showMissing ? L"true" : L"false", g_ini);
        *action = ACT_MISSING;
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("%s", wl_tr("Les jeux que windowsloader connaît mais qui ne sont pas dans le dossier des jeux, grisés : leur fiche "
                                      "se lit, ils ne se lancent pas."));
    ImGui::PopItemFlag();

    float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (!g_count)
    {
        ImGui::TextWrapped(wl_tr("Aucun jeu trouvé dans %s. Choisissez le dossier des jeux en haut : chaque dossier qui y contient un jeu reconnu "
                                 "par windowsloader devient une ligne de la liste."),
                           dir);
    }
    else
    {
        if (*selected >= g_count)
            *selected = g_count - 1;
        ImGui::BeginChild("list", ImVec2(avail.x * 0.42f, avail.y - footer), ImGuiChildFlags_Borders);
        ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, true); // Tab is no move in the list
        for (int i = 0; i < g_count; i++)
        {
            ImGui::PushID(i);
            if (g_focusSelected && *selected == i)
            {
                ImGui::SetKeyboardFocusHere();
                ImGui::SetScrollHereY();
                g_focusSelected = 0;
            }
            Entry *item = &g_entries[i];
            int cut = ImGui::CalcTextSize(item->label).x > ImGui::GetContentRegionAvail().x;
            if (item->missing)
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            if (ImGui::Selectable(item->label, *selected == i, ImGuiSelectableFlags_AllowDoubleClick))
            {
                *selected = i;
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !item->missing)
                    *action = ACT_PLAY;
            }
            if (item->missing)
                ImGui::PopStyleColor();
            if (cut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
                hover_text(NULL, item->label);
            if (ImGui::IsItemFocused())
                *selected = i;
            // Right click: the game selected and its menu, as linuxloader's picker has it
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
                *selected = i;
            if (ImGui::BeginPopupContextItem("##menu"))
            {
                ImGui::BeginDisabled(item->missing != 0);
                if (ImGui::MenuItem(wl_tr("Options du jeu")))
                    options_open(item);
                if (ImGui::MenuItem(wl_tr("Créer un fichier de lancement")))
                    write_launch_file(item, i);
                if (ImGui::MenuItem(wl_tr("Lancer le jeu")))
                {
                    *selected = i;
                    *action = ACT_PLAY;
                }
                ImGui::Separator();
                if (ImGui::MenuItem(wl_tr("Ouvrir le dossier du jeu")))
                    open_path(item->folder);
                // Its own settings file only, <short name>.ini beside windowsloader.ini
                wchar_t own[MAX_PATH];
                own_ini(item, own);
                if (GetFileAttributesW(own) != INVALID_FILE_ATTRIBUTES && ImGui::MenuItem(wl_tr("Ouvrir l'ini du jeu")))
                    open_path(own);
                ImGui::EndDisabled();
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        ImGui::PopItemFlag();
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("pane", ImVec2(0, avail.y - footer), ImGuiChildFlags_Borders);
        Entry *e = &g_entries[*selected];
        if (!e->artTried && !e->missing)
            load_art(e);
        if (e->art)
        {
            float w = ImGui::GetContentRegionAvail().x, h = w * e->artH / e->artW;
            float maxH = ImGui::GetContentRegionAvail().y * 0.45f;
            if (h > maxH)
                w = maxH * e->artW / e->artH, h = maxH;
            ImGui::Image((ImTextureID)(intptr_t)e->art, ImVec2(w, h));
        }
        ImGui::PushFont(NULL, ImGui::GetFontSize() * 1.35f);
        ImGui::TextWrapped("%s", e->title);
        ImGui::PopFont();
        ImVec4 color;
        const char *state = state_text(e->game->state, &color);
        if (e->otherVersion)
        {
            color = ImVec4(0.9f, 0.45f, 0.4f, 1);
            state = wl_tr("Version non prise en charge : le jeu peut s'arrêter sur une erreur");
        }
        if (e->missing)
            ImGui::TextDisabled("%s", wl_tr("Absent du dossier des jeux"));
        else
            ImGui::TextColored(color, "%s", state);
        ImGui::Spacing();
        char platform[128];
        // The table's texts (WL_N) in the language shown
        snprintf(platform, sizeof platform, "%s%s%s", wl_tr(e->game->platform), e->game->year[0] ? ", " : "", e->game->year);
        field(wl_tr("Plateforme"), platform);
        char versions[256];
        wl_known_versions(e->game, wl_tr("celle connue"), versions, sizeof versions);
        if (!e->missing)
            field(wl_tr("Version"), e->otherVersion ? wl_tr("une autre") : e->game->version);
        field(wl_tr("Versions prises en charge"), versions);
        field(wl_tr("Dossier"), e->exeDir);
        field(wl_tr("Programme"), e->exeShown);
        field(wl_tr("Arguments"), e->args);
        // Another version: what the supported ones get is not known for it
        if (!e->otherVersion)
        {
            field(wl_tr("Retour de force"), feature_text(e->game->ffb));
            field(wl_tr("Link"), feature_text(e->game->link));
            field(wl_tr("Émulé"), wl_tr(e->game->note));
        }
        ImGui::Spacing();
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::BeginDisabled(e->missing != 0);
        if (ImGui::Button(wl_tr("Jouer (Entrée)")))
            *action = ACT_PLAY;
        ImGui::SameLine();
        if (ImGui::Button(wl_tr("Options du jeu (O)")))
            options_open(e);
        ImGui::EndDisabled();
        ImGui::PopItemFlag();
        if (g_launchStatus[0] && g_launchStatusFor == *selected)
        {
            ImGui::PushTextWrapPos(0);
            ImGui::TextDisabled("%s", g_launchStatus);
            ImGui::PopTextWrapPos();
        }
        ImGui::EndChild();
    }

    // The buttons are for the mouse: the keyboard and the gamepad stay in the list, Enter plays
    ImGui::Separator();
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    if (ImGui::Button(wl_tr("Actualiser (F5)")))
        *action = ACT_RESCAN;
    ImGui::SameLine();
    int quit = ImGui::Button(wl_tr("Quitter (Échap)"));
    // The interface's language (lang.h): at once, and kept in [Launcher] LANGUAGE, which the
    // game's menu reads too
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12);
    if (wl_lang_combo("##language"))
    {
        wchar_t setting[16];
        if (!g_iniReadOnly)
            WritePrivateProfileStringW(L"Launcher", L"LANGUAGE", wide(wl_lang_setting(), setting, 16), g_ini);
        g_retitle = 1;
    }
    // The games' log, windowsloader.log ([Launcher] LOG): from the next start
    ImGui::SameLine();
    if (ImGui::Checkbox(wl_tr("Journal"), &g_log) && !g_iniReadOnly)
        WritePrivateProfileStringW(L"Launcher", L"LOG", g_log ? L"true" : L"false", g_ini);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
    {
        char dir[MAX_PATH * 3];
        wl_utf8(g_logDir, dir, sizeof dir);
        char help[MAX_PATH * 4];
        snprintf(help, sizeof help,
                 wl_tr("Le journal des jeux, %s\\windowsloader.log, refait à chaque lancement (pour le débogage) ;\n"
                       "le précédent gardé dans windowsloader.old.log. Pris en compte au prochain lancement d'un jeu."),
                 dir);
        hover_text(NULL, help); // inside the screen, its path broken where it is too long
    }
    ImGui::PopItemFlag();
    ImGui::SameLine();
    const char *keys = wl_tr("Entrée : jouer   Flèches : choisir   O : options du jeu   Clic droit : menu");
    int keysCut = ImGui::CalcTextSize(keys).x > ImGui::GetContentRegionAvail().x;
    ImGui::TextDisabled("  %s", keys);
    if (keysCut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        hover_text(NULL, keys);

    // A game that would not start: what the launcher said, until OK. Its title in the language
    // shown, its name (###failed) the same in all
    int message = 0;
    if (g_message[0] && !ImGui::IsPopupOpen("###failed"))
        ImGui::OpenPopup("###failed");
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x * 0.6f, 0));
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    char failed[96];
    snprintf(failed, sizeof failed, "%s###failed", wl_tr("Le jeu n'a pas démarré"));
    if (ImGui::BeginPopupModal(failed, NULL, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings))
    {
        message = 1;
        ImGui::TextWrapped("%s", g_message);
        ImGui::Spacing();
        int keys = GetTickCount64() >= g_keysFrom;
        if (ImGui::Button(wl_tr("OK (Entrée)")) ||
            (keys && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
                      ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false))))
        {
            g_message[0] = 0;
            g_focusSelected = 1;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    int options = options_draw();
    // The list's menu open, or closed this frame (its Escape or Enter is its own)
    static int menuBefore;
    int menu = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    int menuNow = menu;
    menu |= menuBefore;
    menuBefore = menuNow;
    ImGui::End();

    if (message || options || menu || fieldUsed || GetTickCount64() < g_keysFrom)
        return quit;
    if (g_count && (ImGui::IsKeyPressed(ImGuiKey_O, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false)))
    {
        options_open(&g_entries[*selected]);
        return quit;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
        ImGui::IsKeyPressed(ImGuiKey_GamepadStart, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false))
        *action = ACT_PLAY;
    if (ImGui::IsKeyPressed(ImGuiKey_F5, false))
        *action = ACT_RESCAN;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_F9, false))
        quit = 1;
    if (*action == ACT_PLAY && (!g_count || g_entries[*selected].missing))
        *action = ACT_NONE;
    return quit;
}

// "windowsloader <version> <edition> — choix du jeu", in the language shown
static const wchar_t *window_title(wchar_t *out, int size)
{
    char title[256];
    snprintf(title, sizeof title, wl_tr("windowsloader %s %s — choix du jeu"), WL_BUILD_VERSION, WL_EDITION);
    return wide(title, out, size);
}

int wl_picker_run(void)
{
    GetModuleFileNameW(NULL, g_selfPath, MAX_PATH);
    wcscpy_s(g_selfDir, MAX_PATH, g_selfPath);
    wchar_t *slash = wcsrchr(g_selfDir, L'\\');
    if (slash)
        *slash = 0;
    swprintf(g_ini, MAX_PATH, L"%s\\windowsloader.ini", g_selfDir);
    // With a write folder ([Paths] WRITE_DIR), its windowsloader.ini is the one read and written,
    // the log there too
    wcscpy_s(g_logDir, MAX_PATH, g_selfDir);
    swprintf(g_controls, MAX_PATH, L"%s\\controls.ini", g_selfDir);
    wchar_t root[MAX_PATH];
    int write = wl_write_dir_root(g_selfDir, NULL, g_ini, root, MAX_PATH);
    if (write > 0 && wl_write_dir_file(root, L"windowsloader.ini", g_ini, MAX_PATH) < 0)
        write = -3;
    // controls.ini too, as the launcher does at a game's start: when it cannot be copied there, both
    // files are read in their first place
    if (write > 0 && wl_write_dir_file(root, L"controls.ini", g_controls, MAX_PATH) < 0)
    {
        write = -3;
        swprintf(g_ini, MAX_PATH, L"%s\\windowsloader.ini", g_selfDir);
    }
    if (write > 0)
        wcscpy_s(g_logDir, MAX_PATH, root);
    else if (write < 0)
        g_iniReadOnly = 1; // nothing written in its stead (writedir.h): the launcher says why, the game shows it
    // The interface's language (lang.h): [Launcher] LANGUAGE, lang\ beside this program
    wchar_t language[16];
    char setting[16];
    GetPrivateProfileStringW(L"Launcher", L"LANGUAGE", L"AUTO", language, 16, g_ini);
    wl_utf8(language, setting, sizeof setting);
    g_log = wl_log_setting(g_ini) != 0;
    {
        wchar_t v[16];
        char u[16];
        GetPrivateProfileStringW(L"Launcher", L"SHOW_MISSING_GAMES", L"", v, 16, g_ini);
        wl_utf8(v, u, sizeof u);
        g_showMissing = wl_parse_bool(u, 0) != 0;
    }
    wl_lang_init(g_selfDir, setting, NULL);

    // Started from the Explorer, the console is this program's alone: it goes away
    DWORD consoles[2];
    if (GetConsoleProcessList(consoles, 2) == 1)
        FreeConsole();

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    ImGui_ImplWin32_EnableDpiAwareness();
    WNDCLASSEXW wc = {sizeof wc, CS_CLASSDC, wnd_proc, 0, 0, GetModuleHandleW(NULL)};
    // windowsloader's logo (launcher.rc), in the taskbar and the title bar
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
    wc.hIconSm = (HICON)LoadImageW(wc.hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                   GetSystemMetrics(SM_CYSMICON), 0);
    if (!wc.hIcon)
        wc.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"windowsloader picker";
    RegisterClassExW(&wc);
    float scale = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY));
    wchar_t title[256];
    // 1280x760, or the whole desktop (maximized) on a smaller screen (a 31 kHz CRT at 512x384)
    int width = (int)(1280 * scale), height = (int)(760 * scale), fitScreen = 0;
    RECT work;
    if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0) && (width > work.right - work.left || height > work.bottom - work.top))
    {
        width = work.right - work.left;
        height = work.bottom - work.top;
        fitScreen = 1;
    }
    HWND wnd = CreateWindowExW(0, wc.lpszClassName, window_title(title, 256), WS_OVERLAPPEDWINDOW, fitScreen ? work.left : CW_USEDEFAULT,
                               fitScreen ? work.top : CW_USEDEFAULT, width, height, NULL, NULL, wc.hInstance, NULL);
    if (!wnd || !create_device(wnd))
    {
        wchar_t text[256];
        MessageBoxW(NULL, wide(wl_tr("Impossible d'ouvrir la fenêtre de choix du jeu (Direct3D 11)."), text, 256), L"windowsloader", MB_ICONERROR);
        return 1;
    }
    ShowWindow(wnd, fitScreen ? SW_SHOWMAXIMIZED : SW_SHOWDEFAULT);
    UpdateWindow(wnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    ImGui::StyleColorsDark();
    ImGui::GetStyle().ScaleAllSizes(scale);
    wchar_t fonts[MAX_PATH];
    char font[MAX_PATH * 3];
    GetWindowsDirectoryW(fonts, MAX_PATH);
    wcscat_s(fonts, MAX_PATH, L"\\Fonts\\segoeui.ttf");
    wl_utf8(fonts, font, sizeof font);
    if (GetFileAttributesW(fonts) == INVALID_FILE_ATTRIBUTES || !io.Fonts->AddFontFromFileTTF(font, 19.0f * scale))
        io.Fonts->AddFontDefault();
    ImGui_ImplWin32_Init(wnd);
    ImGui_ImplDX11_Init(g_dev, g_ctx);

    find_games_dir();
    scan_games();

    int selected = 0, done = 0;
    while (!done)
    {
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT)
                done = 1;
        }
        if (done)
            break;
        if (IsIconic(wnd)) // reduced: nothing to draw, and Present would no longer wait for the screen
        {
            MsgWaitForMultipleObjects(0, NULL, FALSE, 100, QS_ALLINPUT);
            continue;
        }
        if (g_resizeW)
        {
            release_target();
            g_swap->ResizeBuffers(0, g_resizeW, g_resizeH, DXGI_FORMAT_UNKNOWN, 0);
            g_resizeW = g_resizeH = 0;
            create_target();
        }
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        int action = ACT_NONE;
        if (draw(&selected, &action))
            done = 1;
        if (g_retitle)
        {
            wchar_t title[256];
            SetWindowTextW(wnd, window_title(title, 256));
            g_retitle = 0;
        }
        ImGui::Render();
        static const float clear[4] = {0.08f, 0.08f, 0.1f, 1};
        g_ctx->OMSetRenderTargets(1, &g_rtv, NULL);
        g_ctx->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_swap->Present(1, 0);
        if (done)
            break;
        if (action == ACT_PLAY)
            play(wnd, &g_entries[selected]);
        else if (action == ACT_FOLDER)
            choose_games_dir(wnd);
        else if (action == ACT_SETDIR)
        {
            wchar_t typed[MAX_PATH];
            set_games_dir(wide(g_dirEdit, typed, MAX_PATH));
        }
        else if (action == ACT_RESCAN || action == ACT_MISSING)
        {
            // The same game kept selected, when it is still listed
            char label[sizeof g_entries[0].label] = "";
            if (selected < g_count)
                snprintf(label, sizeof label, "%s", g_entries[selected].label);
            scan_games();
            for (int i = 0; i < g_count; i++)
                if (!strcmp(g_entries[i].label, label))
                    selected = i;
        }
    }

    free_entries();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    release_target();
    g_swap->Release();
    g_ctx->Release();
    g_dev->Release();
    DestroyWindow(wnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    CoUninitialize();
    return 0;
}
