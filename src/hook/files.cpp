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

// The game's files: what it opens, looks for, creates and reads from .ini files, logged; its fixed
// folders redirected, its writes sent to the write folder, what it reads changed for its module.
// Device handles (COM, HID) are handed to devices.cpp, which logs their traffic.

#include <windows.h>
#include <shlobj.h>
#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wctype.h>

#include "devices.h"
#include "game.h"
#include "hooks.h"
#include "log.h"
#include "settings.h"
#include "vdev.h"
#include "vhid.h"
#include "wlshared.h"

// Plain file events are many; past this count only devices are still logged
#define FILE_EVENT_LIMIT 5000

static volatile LONG g_fileEvents;

static int file_event(void)
{
    LONG n = InterlockedIncrement(&g_fileEvents);
    if (n == FILE_EVENT_LIMIT + 1)
        wl_log("further file events not logged (limit %d)", FILE_EVENT_LIMIT);
    return n <= FILE_EVENT_LIMIT;
}

static const char *disposition(DWORD d)
{
    switch (d)
    {
    case CREATE_NEW:
        return "create-new";
    case CREATE_ALWAYS:
        return "create";
    case OPEN_EXISTING:
        return "open";
    case OPEN_ALWAYS:
        return "open-always";
    case TRUNCATE_EXISTING:
        return "truncate";
    default:
        return "?";
    }
}

static const char *result(HANDLE h, DWORD err, char *buf, size_t size)
{
    if (h == INVALID_HANDLE_VALUE)
        snprintf(buf, size, "failed (error %lu)", err);
    else
        snprintf(buf, size, "%p", h);
    return buf;
}

// ------------------------------------------------------------------------------
// A game's own log that can grow without end (Daytona's GameData\debug.txt and its memory dumps):
// once a handle on it has had its share written, the game's further writes are dropped (and told
// done), so it cannot fill the disk
// ------------------------------------------------------------------------------

static char g_capName[64];
static unsigned long long g_capBytes;

struct CappedFile
{
    HANDLE h;
    unsigned long long written;
    int told;
};
static CappedFile g_capped[8];
static SRWLOCK g_capLock = SRWLOCK_INIT;

void wl_files_cap(const char *nameEnd, unsigned long long maxBytes)
{
    snprintf(g_capName, sizeof g_capName, "%s", nameEnd);
    g_capBytes = maxBytes;
}

static void cap_track(const char *path, HANDLE h)
{
    size_t n = strlen(path), m = strlen(g_capName);
    if (!m || h == INVALID_HANDLE_VALUE || n < m || _stricmp(path + n - m, g_capName))
        return;
    AcquireSRWLockExclusive(&g_capLock);
    for (int i = 0; i < (int)(sizeof g_capped / sizeof g_capped[0]); i++)
        if (!g_capped[i].h)
        {
            g_capped[i].h = h;
            g_capped[i].written = 0;
            g_capped[i].told = 0;
            break;
        }
    ReleaseSRWLockExclusive(&g_capLock);
}

// 1 when the write is dropped
static int cap_write(HANDLE h, DWORD size)
{
    int drop = 0, tell = 0;
    AcquireSRWLockExclusive(&g_capLock);
    for (int i = 0; i < (int)(sizeof g_capped / sizeof g_capped[0]); i++)
        if (g_capped[i].h == h)
        {
            drop = g_capped[i].written >= g_capBytes;
            if (!drop)
                g_capped[i].written += size;
            else if (!g_capped[i].told)
                tell = g_capped[i].told = 1;
        }
    ReleaseSRWLockExclusive(&g_capLock);
    if (tell)
        wl_log("WriteFile ...%s: %llu MB written, the game's further writes dropped", g_capName, g_capBytes >> 20);
    return drop;
}

static void cap_forget(HANDLE h)
{
    AcquireSRWLockExclusive(&g_capLock);
    for (int i = 0; i < (int)(sizeof g_capped / sizeof g_capped[0]); i++)
        if (g_capped[i].h == h)
            g_capped[i].h = NULL;
    ReleaseSRWLockExclusive(&g_capLock);
}

// ------------------------------------------------------------------------------
// A game's file changed as it is read (wl_files_read_filter): its handles opened for reading
// remembered, what each read gives passed to the module's function
// ------------------------------------------------------------------------------

static wchar_t g_filterName[64];
static WlReadFilter g_filter;
static HANDLE g_filtered[8];
static SRWLOCK g_filterLock = SRWLOCK_INIT;

static int wild(const wchar_t *name, const wchar_t *pat, const wchar_t *end);

void wl_files_read_filter(const char *name, WlReadFilter fn)
{
    MultiByteToWideChar(CP_UTF8, 0, name, -1, g_filterName, (int)(sizeof g_filterName / sizeof g_filterName[0]));
    g_filter = fn;
}

static void filter_track(const char *path, DWORD access, HANDLE h)
{
    if (!g_filter || h == INVALID_HANDLE_VALUE || !(access & (GENERIC_READ | GENERIC_ALL | FILE_READ_DATA)))
        return;
    const char *name = wl_path_name(path);
    wchar_t wname[MAX_PATH];
    if (!MultiByteToWideChar(CP_UTF8, 0, name, -1, wname, MAX_PATH) || !wild(wname, g_filterName, g_filterName + wcslen(g_filterName)))
        return;
    AcquireSRWLockExclusive(&g_filterLock);
    for (int i = 0; i < (int)(sizeof g_filtered / sizeof g_filtered[0]); i++)
        if (!g_filtered[i])
        {
            g_filtered[i] = h;
            break;
        }
    ReleaseSRWLockExclusive(&g_filterLock);
}

static int filter_has(HANDLE h)
{
    int has = 0;
    AcquireSRWLockShared(&g_filterLock);
    for (int i = 0; i < (int)(sizeof g_filtered / sizeof g_filtered[0]); i++)
        if (g_filtered[i] == h)
            has = 1;
    ReleaseSRWLockShared(&g_filterLock);
    return has;
}

static void filter_forget(HANDLE h)
{
    AcquireSRWLockExclusive(&g_filterLock);
    for (int i = 0; i < (int)(sizeof g_filtered / sizeof g_filtered[0]); i++)
        if (g_filtered[i] == h)
            g_filtered[i] = NULL;
    ReleaseSRWLockExclusive(&g_filterLock);
}

// ------------------------------------------------------------------------------
// Fixed folders redirected (wl_files_redirect): C:\Sega, a Taito Type X's D:\ and E:\...
// ------------------------------------------------------------------------------

// A copy on the drive it redirects (SWDC in D:\games\SWDC, its D:\ in D:\games\SWDC\D): the
// folder holding the redirection's own folder, the game's, is left alone, else the game's own
// files are looked for under the redirection's folder (D:\games\SWDC\D\games\SWDC\App\...); that
// folder itself when the one holding it is a drive's root
static struct
{
    char from[MAX_PATH], to[MAX_PATH];
    wchar_t toW[MAX_PATH];
    size_t len;
    int prefix; // the text replaced as it is, no separator added (wl_files_redirect_prefix)
    wchar_t keep[MAX_PATH]; // the game's folder, not redirected
    volatile LONG told;
} g_redirs[48]; // Sega Rally 3's Revo tracks: one each (segarally3.cpp)
static int g_redirCount;

static void own_dir(void);

static void add_redirect(const char *from, const char *to, int prefix)
{
    if (g_redirCount >= (int)(sizeof g_redirs / sizeof g_redirs[0]))
        return;
    snprintf(g_redirs[g_redirCount].from, MAX_PATH, "%s", from);
    snprintf(g_redirs[g_redirCount].to, MAX_PATH, "%s", to);
    size_t len = strlen(g_redirs[g_redirCount].from);
    while (!prefix && len && (g_redirs[g_redirCount].from[len - 1] == '\\' || g_redirs[g_redirCount].from[len - 1] == '/'))
        g_redirs[g_redirCount].from[--len] = 0;
    g_redirs[g_redirCount].len = len;
    g_redirs[g_redirCount].prefix = prefix;
    MultiByteToWideChar(CP_ACP, 0, g_redirs[g_redirCount].to, -1, g_redirs[g_redirCount].toW, MAX_PATH);
    wchar_t *keep = g_redirs[g_redirCount].keep;
    DWORD kn = GetFullPathNameW(g_redirs[g_redirCount].toW, MAX_PATH, keep, NULL);
    if (!kn || kn >= MAX_PATH) // past the buffer: the size it needs, nothing written
        keep[0] = 0;
    size_t k = wcslen(keep);
    while (k > 3 && keep[k - 1] == L'\\')
        keep[--k] = 0;
    wchar_t *slash = wcsrchr(keep, L'\\');
    if (slash && slash - keep > 2)
        *slash = 0;
    own_dir();
    wl_log("files: %s redirected to %s%s", g_redirs[g_redirCount].from, g_redirs[g_redirCount].to, prefix ? " (as a prefix)" : "");
    g_redirCount++;
}

// The path in folder (its first len characters, no case, '/' as '\'); a drive's root never
static int under(const wchar_t *path, const wchar_t *folder, size_t len)
{
    size_t i = 0;
    while (len > 3 && (folder[len - 1] == L'\\' || folder[len - 1] == L'/'))
        len--;
    if (len <= 3)
        return 0;
    while (i < len && path[i] && towlower(path[i] == L'/' ? L'\\' : path[i]) == towlower(folder[i]))
        i++;
    return i == len && (!path[i] || path[i] == L'\\' || path[i] == L'/');
}

// windowsloader's own folders on a redirected drive (E:\windowsloader beside the game's
// E:\windowsloader\games\D1GP: its controls.ini would be looked for in the game's folder, and no
// control bound): the one of its DLL, the one of its settings file, the write folder, left in their
// places; a drive's root cannot be (the game's drive would not be redirected)
static wchar_t g_ownDir[MAX_PATH];
static volatile LONG g_ownTold;
static const wchar_t *write_root(void);

static void own_dir(void)
{
    HMODULE self = NULL;
    if (g_ownDir[0] || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                           (LPCWSTR)(void *)own_dir, &self) ||
        !GetModuleFileNameW(self, g_ownDir, MAX_PATH))
        return;
    wchar_t *slash = wcsrchr(g_ownDir, L'\\');
    if (slash)
        *slash = 0;
    if (wcslen(g_ownDir) <= 3)
        wl_log("files: windowsloader is in the root of %ls: on a drive the game's folders are redirected from, its own files are "
               "looked for in the game's folder; put it in a folder of its own",
               g_ownDir);
}

static int own(int r, const wchar_t *path)
{
    const wchar_t *settings = wl_settings_file();
    const wchar_t *slash = settings ? wcsrchr(settings, L'\\') : NULL;
    const wchar_t *folder = NULL;
    if (under(path, g_ownDir, wcslen(g_ownDir)))
        folder = g_ownDir;
    else if (slash && under(path, settings, (size_t)(slash - settings)))
        folder = settings;
    else if (under(path, write_root(), wcslen(write_root())))
        folder = write_root();
    if (!folder)
        return 0;
    if (!InterlockedExchange(&g_ownTold, 1))
        wl_log("files: %ls left in its place (windowsloader's own files, on the drive %s redirects)", path, g_redirs[r].from);
    return 1;
}

// The path in redirection r's kept folder (the game's), or in windowsloader's own
static int kept(int r, const wchar_t *path)
{
    const wchar_t *keep = g_redirs[r].keep;
    if (!under(path, keep, wcslen(keep)))
        return own(r, path);
    if (!InterlockedExchange(&g_redirs[r].told, 1))
        wl_log("files: %ls left in its place (the game's folder, on the drive %s redirects)", keep, g_redirs[r].from);
    return 1;
}

static int keptA(int r, const char *path)
{
    wchar_t w[MAX_PATH * 2];
    return MultiByteToWideChar(CP_ACP, 0, path, -1, w, MAX_PATH * 2) && kept(r, w);
}

void wl_files_redirect(const char *from, const char *to)
{
    add_redirect(from, to, 0);
}

void wl_files_redirect_prefix(const char *from, const char *to)
{
    add_redirect(from, to, 1);
}

static int same_char(int a, int b)
{
    if (a == '/')
        a = '\\';
    if (b == '/')
        b = '\\';
    return tolower(a) == tolower(b);
}

// A drive ("E:"): "E:.\data" is relative to its current folder, its root here (Chase H.Q. 2's fonts;
// the Taito module gives E:\ as the current folder)
static int is_drive(int r)
{
    return g_redirs[r].len == 2 && g_redirs[r].from[1] == ':';
}

// The path itself, or the same one under the redirected folder (written in buf)
static const char *redir(const char *path, char *buf, size_t size)
{
    for (int r = 0; path && r < g_redirCount; r++)
    {
        size_t i = 0;
        while (i < g_redirs[r].len && same_char((unsigned char)path[i], (unsigned char)g_redirs[r].from[i]))
            i++;
        const char *rest = path + i;
        int relative = *rest && *rest != '\\' && *rest != '/';
        if (i < g_redirs[r].len || (relative && !is_drive(r) && !g_redirs[r].prefix) || keptA(r, path))
            continue;
        snprintf(buf, size, relative && !g_redirs[r].prefix ? "%s\\%s" : "%s%s", g_redirs[r].to, rest);
        return buf;
    }
    return path;
}

static const wchar_t *redirW(const wchar_t *path, wchar_t *buf, size_t size)
{
    for (int r = 0; path && r < g_redirCount; r++)
    {
        size_t i = 0;
        while (i < g_redirs[r].len && path[i] <= 0x7F && same_char(path[i], (unsigned char)g_redirs[r].from[i]))
            i++;
        const wchar_t *rest = path + i;
        int relative = *rest && *rest != L'\\' && *rest != L'/';
        if (i < g_redirs[r].len || (relative && !is_drive(r) && !g_redirs[r].prefix) || kept(r, path))
            continue;
        swprintf(buf, size, relative && !g_redirs[r].prefix ? L"%s\\%s" : L"%s%s", g_redirs[r].toW, rest);
        return buf;
    }
    return path;
}

const wchar_t *wl_files_redirectedW(const wchar_t *path, wchar_t *buf, size_t size)
{
    return redirW(path, buf, size);
}

// ------------------------------------------------------------------------------
// The write folder (--write-dir, [Paths] WRITE_DIR, linuxloader's): the game's folders are only
// read. What the game writes goes to WRITE_DIR\<game>\<drive>\<path> (\\server\share\... to
// WRITE_DIR\<game>\UNC\server\share\...), a file opened to be modified copied there first; what it
// reads comes from there when it is there, else from its place; a folder's listing joins both, the
// write folder's first. The system's folders have folders of their own there: the user's AppData in
// WRITE_DIR\<game>\appdata, the temporary folder in temp, ProgramData in programdata, Windows' in
// windows, so a disk under a write filter (UWF) but for the write folder keeps all the game writes.
// The write folder itself and devices are left alone. A file removed that is only in its first
// place stays there (as in linuxloader), missing to the game for the rest of its run (gone_add).
// Applied after the redirections above, on the full path:
// it takes a game writing above its program's folder (Crazy Ride's Saved) or on a drive redirected
// into it (D:, E:, F:...) as well. Without a write folder, nothing changes.
// A write folder that cannot be used (the launcher's WL_ENV_WRITE_DENIED, or WRITE_DIR\<game> not
// made or a file not written there) is still the one written to: nothing goes anywhere else, the
// game's files are read in their places, its writes fail there: the writes are lost, and nothing is
// ever written in the protected folders, the same rule as the other emulators (Flycast,
// Supermodel). windowsloader's own writes too (its settings, the game's NVRAM): any write
// on a disk outside the write folder is refused, but the agent's pictures. Some files a game cannot
// start without (Wangan Midnight's bookkeeping, F:\BK_*.bin: "bookkeep: file broken", the game
// stopped) are named by a filter on their names ([Paths] TEMP_WRITES and the game's module,
// wl_files_temp_writes): those are written to working copies in Windows' temporary folder,
// %TEMP%\windowsloader-nosave-<pid>, made from their first place, read back by the game during its
// run, then removed by the launcher (at the end, and at the next start after a crash), as
// linuxloader does (its writeDir.c): nothing kept, nothing written in the usual places
// ------------------------------------------------------------------------------

#define WL_PATH (MAX_PATH * 2)

static wchar_t g_writeGame[MAX_PATH];   // WRITE_DIR\<game>, L"" when not in use
static wchar_t g_writeFailed[MAX_PATH]; // the one that cannot be written (WRITE_DIR or WRITE_DIR\<game>)
static wchar_t g_writeRoot[MAX_PATH];   // WRITE_DIR
static int g_writeDenied;               // it cannot be written: every write outside it refused
static __declspec(thread) int g_writeAllowed; // windowsloader's own file the agent asked for
static wchar_t g_tempGame[MAX_PATH];    // then: the working copies' folder, %TEMP%\windowsloader-nosave-<pid>
static wchar_t g_tempNames[1024];       // the files written there: their names' wildcards, ';' between them
static __declspec(thread) int g_tempForced; // wl_files_write_path: a board's memory windowsloader keeps

static const wchar_t *write_root(void)
{
    return g_writeRoot;
}

// The system's folders, each in a folder of its own (sub) in WRITE_DIR\<game>; the most precise one
// decides (the temporary folder is in AppData\Local). The write folder itself is left alone (sub NULL)
static struct
{
    wchar_t folder[MAX_PATH];
    const wchar_t *sub;
} g_rules[10];
static int g_ruleCount;

static void add_rule(const wchar_t *path, const wchar_t *sub)
{
    wchar_t full[MAX_PATH];
    if (!path || !path[0] || g_ruleCount >= (int)(sizeof g_rules / sizeof g_rules[0]))
        return;
    DWORD n0 = GetFullPathNameW(path, MAX_PATH, full, NULL);
    if (!n0 || n0 >= MAX_PATH)
        return;
    size_t n = wcslen(full);
    while (n > 3 && full[n - 1] == L'\\')
        full[--n] = 0;
    wcscpy_s(g_rules[g_ruleCount].folder, MAX_PATH, full);
    g_rules[g_ruleCount++].sub = sub;
}

// path inside folder (no case): what follows it, else NULL
static const wchar_t *inside(const wchar_t *path, const wchar_t *folder)
{
    size_t n = wcslen(folder);
    if (!n || _wcsnicmp(path, folder, n))
        return NULL;
    if (path[n] == L'\\')
        return path + n + 1;
    return path[n] ? NULL : path + n;
}

int wl_files_write_state(const wchar_t **folder)
{
    *folder = g_writeDenied ? g_writeFailed : g_writeGame;
    return g_writeDenied ? -1 : g_writeGame[0] ? 1 : 0;
}

void wl_files_allow_writes(int on)
{
    g_writeAllowed = on;
}

void wl_files_temp_writes(const char *names)
{
    if (!names || !names[0])
        return;
    const size_t cap = sizeof g_tempNames / sizeof g_tempNames[0];
    size_t was = wcslen(g_tempNames), n = was;
    if (n && n + 1 < cap)
        g_tempNames[n++] = L';';
    // names that do not fit (or not UTF-8): none of them added, the list kept as it was
    if (n + 1 >= cap || !MultiByteToWideChar(CP_UTF8, 0, names, -1, g_tempNames + n, (int)(cap - n)))
        g_tempNames[was] = 0;
}

// A name and a wildcard (* and ?), without case
static int wild(const wchar_t *name, const wchar_t *pat, const wchar_t *end)
{
    for (; pat < end; pat++, name++)
    {
        if (*pat == L'*')
        {
            for (const wchar_t *n = name;; n++)
            {
                if (wild(n, pat + 1, end))
                    return 1;
                if (!*n)
                    return 0;
            }
        }
        if (!*name || (*pat != L'?' && towlower(*pat) != towlower(*name)))
            return 0;
    }
    return !*name;
}

// A file the game cannot run without, whose writes go to a working copy (the filter on its name)
static int essential(const wchar_t *full)
{
    if (g_tempForced)
        return 1;
    const wchar_t *name = wcsrchr(full, L'\\');
    name = name ? name + 1 : full;
    for (const wchar_t *p = g_tempNames; *p;)
    {
        while (*p == L';' || *p == L' ')
            p++;
        const wchar_t *end = p;
        while (*end && *end != L';')
            end++;
        const wchar_t *last = end;
        while (last > p && last[-1] == L' ')
            last--;
        if (last > p && wild(name, p, last))
            return 1;
        p = end;
    }
    return 0;
}

// The working copies' folder: the essential files named ([Paths] TEMP_WRITES and the game's)
static void temp_setup(void)
{
    wchar_t t[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, t))
        return;
    // The launcher's: one for the game and its companions (amdaemon), which share their files
    if (!GetEnvironmentVariableW(WL_ENV_NOSAVE, g_tempGame, MAX_PATH) || !g_tempGame[0])
        swprintf(g_tempGame, MAX_PATH, L"%swindowsloader-nosave-%lu", t, GetCurrentProcessId());
    char names[512];
    wl_settings_get("Paths", "TEMP_WRITES", "", names, sizeof names);
    wl_files_temp_writes(names);
    char u[MAX_PATH * 2], f[sizeof g_tempNames * 3];
    wl_log("files: the files %s written to working copies in %s, removed at the end (nothing else written)",
           g_tempNames[0] ? wl_u8(g_tempNames, f, sizeof f) : "(none named)", wl_u8(g_tempGame, u, sizeof u));
}

// A file made, written and removed in the folder: 0 when all three went, else the error
static DWORD probe(const wchar_t *folder)
{
    wchar_t p[MAX_PATH];
    swprintf(p, MAX_PATH, L"%s\\windowsloader-probe-%lu.tmp", folder, GetCurrentProcessId());
    wl_busy_enter();
    DWORD err = 0, n = 0;
    HANDLE f = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY, NULL);
    if (f == INVALID_HANDLE_VALUE)
        err = GetLastError();
    else
    {
        if (!WriteFile(f, "windowsloader", 13, &n, NULL) || n != 13)
            err = GetLastError() ? GetLastError() : ERROR_WRITE_FAULT;
        CloseHandle(f);
        if (!DeleteFileW(p) && !err)
            err = GetLastError();
    }
    wl_busy_leave();
    return err;
}

static int make_dirs(const wchar_t *dir);

// The seed folder's files (linuxloader's seedFolder, the same author): from's tree copied into to,
// each file absent there copied, one already there never replaced. relative: from's place under
// <seed>\<game>, for the log. The count copied
static int seed_folder(const wchar_t *from, const wchar_t *to, const wchar_t *relative)
{
    wchar_t pattern[MAX_PATH];
    swprintf(pattern, MAX_PATH, L"%s\\*", from);
    WIN32_FIND_DATAW e;
    HANDLE h = FindFirstFileW(pattern, &e);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    int copied = 0;
    char u[MAX_PATH * 2];
    do
    {
        if (!wcscmp(e.cFileName, L".") || !wcscmp(e.cFileName, L".."))
            continue;
        wchar_t source[MAX_PATH], target[MAX_PATH], name[MAX_PATH];
        swprintf(source, MAX_PATH, L"%s\\%s", from, e.cFileName);
        swprintf(target, MAX_PATH, L"%s\\%s", to, e.cFileName);
        swprintf(name, MAX_PATH, relative[0] ? L"%s\\%s" : L"%s%s", relative, e.cFileName);
        if (e.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            CreateDirectoryW(target, NULL);
            copied += seed_folder(source, target, name);
        }
        else if (GetFileAttributesW(target) == INVALID_FILE_ATTRIBUTES)
        {
            if (CopyFileW(source, target, TRUE))
            {
                copied++;
                wl_log("files: %s seeded from the seed folder", wl_u8(name, u, sizeof u));
            }
            else
                wl_log("files: %s could not be seeded from the seed folder (error %lu)", wl_u8(name, u, sizeof u), GetLastError());
        }
    } while (FindNextFileW(h, &e));
    FindClose(h);
    return copied;
}

void wl_files_write_dir(void)
{
    wchar_t root[MAX_PATH];
    if (!GetEnvironmentVariableW(WL_ENV_WRITE_DIR, root, MAX_PATH) || !root[0])
        return;
    // The game's short name as a folder's (a companion's: its game's), the program's when the game
    // is not known
    char name[64];
    snprintf(name, sizeof name, "%s", wl_game_write_name());
    if (!strcmp(name, "unknown"))
    {
        wchar_t exe[MAX_PATH] = L"";
        DWORD len = GetModuleFileNameW(NULL, exe, MAX_PATH);
        const wchar_t *base = wcsrchr(exe, L'\\');
        if (!len || len >= MAX_PATH || !WideCharToMultiByte(CP_ACP, 0, base ? base + 1 : exe, -1, name, sizeof name, NULL, NULL))
            snprintf(name, sizeof name, "unknown"); // its name not read, or too long: "unknown" kept
        char *dot = strrchr(name, '.');
        if (dot)
            *dot = 0;
    }
    for (char *c = name; *c; c++)
        if (!isalnum((unsigned char)*c) && *c != '-' && *c != '_' && *c != '.')
            *c = '_';
    swprintf(g_writeGame, MAX_PATH, L"%s\\%S", root, name);
    wcscpy_s(g_writeRoot, MAX_PATH, root);
    char u[MAX_PATH * 2];
    wchar_t denied[8];
    if (GetEnvironmentVariableW(WL_ENV_WRITE_DENIED, denied, 8) && denied[0] == L'1')
    {
        // The launcher's: WRITE_DIR itself cannot be written (it says why)
        g_writeDenied = 1;
        wcscpy_s(g_writeFailed, MAX_PATH, root);
        wl_log("files: the write folder %s is not used: it cannot be written (the launcher's test); nothing is saved: the settings "
               "and the game's saves are read in their usual places and not written",
               wl_u8(root, u, sizeof u));
    }
    else
    {
        // made folder by folder (CreateDirectory), not by the shell: this runs as windowsloader's
        // DLL loads, under Windows' loader lock, where shell32's SHCreateDirectoryEx can block for
        // ever (Crazy Speed: "the DLL did not load within 60 s")
        int there = make_dirs(g_writeGame);
        DWORD made = there ? 0 : GetLastError();
        DWORD err = !there ? (made ? made : ERROR_PATH_NOT_FOUND) : probe(g_writeGame);
        if (err)
        {
            g_writeDenied = 1;
            wcscpy_s(g_writeFailed, MAX_PATH, g_writeGame);
            wl_log("files: the write folder %s is not used: %s (error %lu); nothing is saved: the settings and the game's saves are "
                   "read in their usual places and not written",
                   wl_u8(g_writeGame, u, sizeof u), there ? "a file cannot be written in it" : "it cannot be made", err);
        }
    }
    // The seed folder (the launcher's --seed-dir or [Paths] SEED_DIR, set only with a usable write
    // folder): <seed>\<game> copied into WRITE_DIR\<game> before the game reads or lists anything, a
    // file already there never replaced (a cloned cabinet's first start: its free play, calibration,
    // link ID). Nothing with a write folder that cannot be written (the writes are lost)
    wchar_t seed[MAX_PATH];
    if (!g_writeDenied && GetEnvironmentVariableW(WL_ENV_SEED_DIR, seed, MAX_PATH) && seed[0])
    {
        wchar_t seedGame[MAX_PATH];
        swprintf(seedGame, MAX_PATH, L"%s\\%S", seed, name);
        DWORD a = GetFileAttributesW(seedGame);
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY))
        {
            wl_busy_enter(); // windowsloader's own copies, not the game's
            int n = seed_folder(seedGame, g_writeGame, L"");
            wl_busy_leave();
            wl_log("files: seed folder: %d file(s) of %s seeded", n, wl_u8(seedGame, u, sizeof u));
        }
        else
            wl_log("files: seed folder: no %s, nothing to seed", wl_u8(seedGame, u, sizeof u));
    }
    // The system's folders in folders of their own: AppData (the caches of Windows, of the graphics
    // driver, of the libraries, some games' saves) in appdata (Roaming, Local, LocalLow), the
    // temporary folder in temp, ProgramData in programdata, Windows' in windows. The rest, the
    // user's profile too (a game on the desktop), under its drive's letter
    wchar_t v[MAX_PATH];
    add_rule(root, NULL);
    if (GetWindowsDirectoryW(v, MAX_PATH))
        add_rule(v, L"windows");
    if (GetEnvironmentVariableW(L"ProgramData", v, MAX_PATH))
        add_rule(v, L"programdata");
    if (GetEnvironmentVariableW(L"USERPROFILE", v, MAX_PATH) && !wcscat_s(v, MAX_PATH, L"\\AppData"))
        add_rule(v, L"appdata");
    if (GetEnvironmentVariableW(L"APPDATA", v, MAX_PATH))
        add_rule(v, L"appdata\\Roaming");
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", v, MAX_PATH))
        add_rule(v, L"appdata\\Local");
    if (GetTempPathW(MAX_PATH, v))
        add_rule(v, L"temp");
    if (g_writeDenied)
    {
        temp_setup();
        add_rule(g_tempGame, NULL); // left alone, as the write folder
    }
    if (!g_writeDenied)
        wl_log("files: the write folder %s: the game's writes go there (AppData in appdata, the temporary folder in temp, ProgramData in "
               "programdata, Windows' in windows, the rest under its drive's letter), its folders are only read",
               wl_u8(g_writeGame, u, sizeof u));
}

// The write folder's path for path (redirected already), in over, the full path in full: 0 when
// the path is left alone
static int overlay_path(const wchar_t *path, wchar_t *full, wchar_t *over)
{
    // Mono gives its folders in the \\?\ form even when they are short: the same folder as without it
    // ("\\?\C:" alone is the volume, left alone)
    int extended = path && !wcsncmp(path, L"\\\\?\\", 4) && iswalpha(path[4]) && path[5] == L':' && path[6] == L'\\';
    if (extended)
        path += 4;
    if (!g_writeGame[0] || !path || !path[0] || (path[0] == L'\\' && path[1] == L'\\' && (path[2] == L'.' || path[2] == L'?')))
        return 0;
    DWORD fn = GetFullPathNameW(path, WL_PATH, full, NULL);
    if (!fn || fn >= WL_PATH || (full[0] == L'\\' && full[1] == L'\\' && (full[2] == L'.' || full[2] == L'?')))
        return 0; // a device too ("NUL", "COM1": \\.\NUL)
    int rule = -1;
    size_t longest = 0;
    for (int i = 0; i < g_ruleCount; i++)
        if (inside(full, g_rules[i].folder) && wcslen(g_rules[i].folder) > longest)
            rule = i, longest = wcslen(g_rules[i].folder);
    if (rule >= 0 && !g_rules[rule].sub)
        return 0;
    // A write folder that cannot be written: an essential file's working copy instead
    const wchar_t *base = g_writeDenied && g_tempGame[0] && essential(full) ? g_tempGame : g_writeGame;
    int n;
    if (rule >= 0)
    {
        const wchar_t *rest = inside(full, g_rules[rule].folder);
        n = swprintf(over, WL_PATH, L"%s\\%s%s%s", base, g_rules[rule].sub, *rest ? L"\\" : L"", rest);
    }
    else if (iswalpha(full[0]) && full[1] == L':' && full[2] == L'\\')
        n = swprintf(over, WL_PATH, L"%s\\%c%s%s", base, towupper(full[0]), full[3] ? L"\\" : L"", full + 3);
    else if (full[0] == L'\\' && full[1] == L'\\')
        n = swprintf(over, WL_PATH, L"%s\\UNC\\%s", base, full + 2);
    else
        return 0;
    if (n <= 0)
        return 0;
    while (n > 3 && over[n - 1] == L'\\')
        over[--n] = 0;
    // Past MAX_PATH (the write folder's name, then the game's whole path), the \\?\ form, which the
    // file calls take
    if (n >= MAX_PATH - 20)
    {
        wchar_t lng[WL_PATH];
        if (over[1] == L':' && swprintf(lng, WL_PATH, L"\\\\?\\%s", over) > 0)
            wcscpy_s(over, WL_PATH, lng);
        else if (over[0] == L'\\' && over[1] == L'\\' && over[2] != L'?' && swprintf(lng, WL_PATH, L"\\\\?\\UNC\\%s", over + 2) > 0)
            wcscpy_s(over, WL_PATH, lng);
    }
    // A long one opens in place in that form only
    if (extended && fn >= MAX_PATH)
    {
        if (fn + 4 >= WL_PATH)
            return 0;
        memmove(full + 4, full, (fn + 1) * sizeof *full);
        memcpy(full, L"\\\\?\\", 4 * sizeof *full);
    }
    return 1;
}

// A folder and those above it made, one by one (the \\?\ form too, which SHCreateDirectoryEx does
// not take): 1 when it is there
static int make_dirs(const wchar_t *dir)
{
    wchar_t p[WL_PATH];
    wcscpy_s(p, WL_PATH, dir);
    // Past the root, which is not made: X:\, \\?\X:\, \\server\share\, \\?\UNC\server\share\ .
    wchar_t *c = p;
    int shares = 0;
    if (!wcsncmp(p, L"\\\\?\\UNC\\", 8))
        c = p + 8, shares = 2;
    else if (!wcsncmp(p, L"\\\\?\\", 4))
        c = p + 7;
    else if (p[0] == L'\\' && p[1] == L'\\')
        c = p + 2, shares = 2;
    else if (p[0] && p[1] == L':')
        c = p + 3;
    while (shares && *c)
        if (*c++ == L'\\')
            shares--;
    wl_busy_enter();
    for (; *c; c++)
        if (*c == L'\\')
        {
            *c = 0;
            CreateDirectoryW(p, NULL);
            *c = L'\\';
        }
    CreateDirectoryW(p, NULL);
    DWORD a = GetFileAttributesW(p);
    wl_busy_leave();
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static DWORD attributes(const wchar_t *path)
{
    wl_busy_enter();
    DWORD a = GetFileAttributesW(path);
    wl_busy_leave();
    return a;
}

static int is_dir(DWORD a)
{
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

// The folders above path made: 1 when they are there
static int make_parents(const wchar_t *path)
{
    wchar_t dir[WL_PATH];
    wcscpy_s(dir, WL_PATH, path);
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (!slash)
        return 0;
    *slash = 0;
    return is_dir(attributes(dir)) || make_dirs(dir);
}

// A file created in a redirected folder (a Taito Type X's D:\bk_info in the game's folder) without a
// write folder: the folders it lacks made first, as the cabinet's drive has them. D1GP never makes
// its bk_info nor its card_backup: without them its bookkeeping's files fail (error 3).
// With a write folder they are made there (ov_create)
static void redirected_parents(const wchar_t *path, DWORD disp)
{
    if (g_writeGame[0] || (disp != CREATE_NEW && disp != CREATE_ALWAYS && disp != OPEN_ALWAYS))
        return;
    wchar_t dir[WL_PATH];
    wcscpy_s(dir, WL_PATH, path);
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (!slash)
        return;
    *slash = 0;
    if (is_dir(attributes(dir)))
        return;
    int made = make_dirs(dir);
    char u[WL_PATH * 3];
    static volatile LONG logged;
    if (InterlockedIncrement(&logged) <= 8)
        wl_log("files: %s %s (a redirected folder the game writes in)", wl_u8(dir, u, sizeof u), made ? "made" : "could not be made");
}

static void redirected_parentsA(const char *path, DWORD disp)
{
    wchar_t w[WL_PATH];
    if (MultiByteToWideChar(CP_ACP, 0, path, -1, w, WL_PATH))
        redirected_parents(w, disp);
}

// Files removed with a write folder whose first place (the game's folder) still has them: that one
// is never removed, so its full path (overlay_path's) is kept here, for this run only (nothing
// saved). From then on only the write folder's copy counts: the file is missing to the game's
// reads, lookups, listings and opens until it is made there anew, and a copy made there and removed
// again does not bring the first place's back. Folders removed are not kept
static wchar_t *g_gone[256];
static volatile LONG g_goneCount;
static SRWLOCK g_goneLock = SRWLOCK_INIT;

static int gone_has(const wchar_t *full)
{
    if (!g_goneCount)
        return 0;
    int has = 0;
    AcquireSRWLockShared(&g_goneLock);
    for (LONG i = 0; i < g_goneCount && !has; i++)
        has = !_wcsicmp(g_gone[i], full);
    ReleaseSRWLockShared(&g_goneLock);
    return has;
}

// A file removed right in folder (a full path, without '\' at its end)
static int gone_in(const wchar_t *folder)
{
    if (!g_goneCount)
        return 0;
    size_t n = wcslen(folder);
    int has = 0;
    AcquireSRWLockShared(&g_goneLock);
    for (LONG i = 0; i < g_goneCount && !has; i++)
        has = !_wcsnicmp(g_gone[i], folder, n) && g_gone[i][n] == L'\\' && !wcschr(g_gone[i] + n + 1, L'\\');
    ReleaseSRWLockShared(&g_goneLock);
    return has;
}

static void gone_add(const wchar_t *full)
{
    if (gone_has(full))
        return;
    wchar_t *copy = _wcsdup(full);
    int kept = 0;
    AcquireSRWLockExclusive(&g_goneLock);
    if (copy && g_goneCount < (LONG)(sizeof g_gone / sizeof g_gone[0]))
    {
        g_gone[g_goneCount] = copy;
        g_goneCount++;
        kept = 1;
    }
    ReleaseSRWLockExclusive(&g_goneLock);
    if (!kept)
        free(copy);
    static volatile LONG logged;
    if (InterlockedIncrement(&logged) <= 50)
    {
        char u[WL_PATH * 2];
        wl_log("files: %s removed or moved away: left in the game's folder, %s", wl_u8(full, u, sizeof u),
               kept ? "missing to the game from now on" : "no room to remember it, still seen by the game");
    }
}

// For reading: the write folder's file when it is there, else path; a file removed (gone_add): the
// write folder's path, where it is missing
static const wchar_t *ov_read(const wchar_t *path, wchar_t *buf)
{
    wchar_t full[WL_PATH];
    if (!overlay_path(path, full, buf))
        return path;
    return attributes(buf) != INVALID_FILE_ATTRIBUTES || gone_has(full) ? buf : path;
}

const wchar_t *wl_files_read_path(const wchar_t *path, wchar_t *buf, size_t size)
{
    wchar_t over[WL_PATH];
    if (!g_writeGame[0] || !path || (!wcschr(path, L'\\') && !wcschr(path, L'/')))
        return path;
    const wchar_t *r = ov_read(path, over);
    if (r == path || wcscpy_s(buf, size, r))
        return path;
    return buf;
}

// For writing: the write folder's path, its folders made; keep: the file is to be modified, its
// first place's copied there first. A write folder that cannot be written, or its folders that
// cannot be made: still its path, where the write fails (never in place)
static const wchar_t *ov_write(const wchar_t *path, int keep, wchar_t *buf)
{
    wchar_t full[WL_PATH];
    if (!overlay_path(path, full, buf))
        return path;
    if (g_writeDenied && !(g_tempGame[0] && inside(buf, g_tempGame)))
        return buf; // there, where it fails
    if (!make_parents(buf))
    {
        static volatile LONG logged;
        if (InterlockedIncrement(&logged) <= 10)
        {
            char u[WL_PATH * 2];
            wl_log("files: the write folder's %s cannot be made: the write fails there (never in place)", wl_u8(buf, u, sizeof u));
        }
        return buf;
    }
    if (keep && attributes(buf) == INVALID_FILE_ATTRIBUTES)
    {
        DWORD a = attributes(full); // a file removed (gone_add) not copied: it is made anew, or missing
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY) && !gone_has(full))
        {
            wl_busy_enter();
            BOOL ok = CopyFileW(full, buf, TRUE);
            // the copy is to be written: a read-only file's attribute not kept (The Fast and the
            // Furious's envmap.stats, read-only in the known copies: its writes would fail, error 5)
            if (ok && (a & FILE_ATTRIBUTE_READONLY))
                SetFileAttributesW(buf, a & ~FILE_ATTRIBUTE_READONLY);
            wl_busy_leave();
            static volatile LONG logged;
            if (InterlockedIncrement(&logged) <= 50)
            {
                char u[WL_PATH * 2];
                wl_log("files: %s copied to the write folder to be modified%s", wl_u8(full, u, sizeof u), ok ? "" : " (failed)");
            }
        }
    }
    else if (keep)
    {
        DWORD a = attributes(buf); // read-only as its first place's: seeded, or copied by the game
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_READONLY) && !(a & FILE_ATTRIBUTE_DIRECTORY))
        {
            wl_busy_enter();
            SetFileAttributesW(buf, a & ~FILE_ATTRIBUTE_READONLY);
            wl_busy_leave();
        }
    }
    return buf;
}

const wchar_t *wl_files_write_path(const wchar_t *path, wchar_t *buf, size_t size)
{
    wchar_t over[WL_PATH];
    if (!g_writeGame[0] || !path || (!wcschr(path, L'\\') && !wcschr(path, L'/')))
        return path;
    g_tempForced = 1; // windowsloader's own (a board's memory): a working copy when nothing can be written
    const wchar_t *r = ov_write(path, 1, over);
    g_tempForced = 0;
    if (r == path || wcscpy_s(buf, size, r))
        return path;
    return buf;
}

// CreateFile's: written (write access, a creation) goes to the write folder, read comes from it when
// the file is there. A folder's handle is taken where the folder is. A write folder that cannot be
// written: a file there opened for writing without being made anew (Frenzy Express' font, opened
// read and write, only read) opened read-only in its place: the game reads it, its writes fail
static const wchar_t *ov_create(const wchar_t *path, DWORD *access, DWORD *disp, wchar_t *buf)
{
    wchar_t full[WL_PATH];
    if (!overlay_path(path, full, buf))
        return path;
    DWORD there = attributes(buf), first = attributes(full);
    // A file removed (gone_add): its first place's taken as missing, only the write folder's counts
    int gone = first != INVALID_FILE_ATTRIBUTES && !is_dir(first) && gone_has(full);
    if (gone)
        first = INVALID_FILE_ATTRIBUTES;
    if (is_dir(there) || is_dir(first))
        return there != INVALID_FILE_ATTRIBUTES ? buf : path;
    const DWORD writing = GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_ATTRIBUTES | FILE_WRITE_EA | DELETE;
    int writes = (*access & writing) || *disp == CREATE_NEW || *disp == CREATE_ALWAYS || *disp == TRUNCATE_EXISTING ||
                 (*disp == OPEN_ALWAYS && there == INVALID_FILE_ATTRIBUTES && first == INVALID_FILE_ATTRIBUTES);
    if (!writes)
        return there != INVALID_FILE_ATTRIBUTES || gone ? buf : path;
    if (g_writeDenied && !(g_tempGame[0] && inside(buf, g_tempGame)) && first != INVALID_FILE_ATTRIBUTES &&
        (*disp == OPEN_EXISTING || *disp == OPEN_ALWAYS))
    {
        if (*access & GENERIC_ALL)
            *access |= GENERIC_READ;
        *access &= ~(writing | WRITE_DAC | WRITE_OWNER);
        if (!*access)
            *access = GENERIC_READ;
        *disp = OPEN_EXISTING;
        static volatile LONG logged;
        if (InterlockedIncrement(&logged) <= 50)
        {
            char u[WL_PATH * 2];
            wl_log("files: %s opened read-only: the write folder cannot be written, its writes fail", wl_u8(full, u, sizeof u));
        }
        return path;
    }
    if (*disp == CREATE_NEW && there == INVALID_FILE_ATTRIBUTES && first != INVALID_FILE_ATTRIBUTES)
        return path; // it exists: CREATE_NEW fails there, as it should
    if (*disp == TRUNCATE_EXISTING && there == INVALID_FILE_ATTRIBUTES && first != INVALID_FILE_ATTRIBUTES)
        *disp = CREATE_ALWAYS;
    return ov_write(path, *disp == OPEN_EXISTING || *disp == OPEN_ALWAYS, buf);
}

// The same for the ANSI calls: the path in the ANSI code page, back and forth
static int to_wide(const char *path, wchar_t *w)
{
    return path && MultiByteToWideChar(CP_ACP, 0, path, -1, w, WL_PATH) > 0;
}

static const char *to_ansi(const wchar_t *mapped, const wchar_t *was, const char *path, char *buf, size_t size)
{
    if (mapped == was || !WideCharToMultiByte(CP_ACP, 0, mapped, -1, buf, (int)size, NULL, NULL))
        return path;
    return buf;
}

static const char *ov_readA(const char *path, char *buf, size_t size)
{
    wchar_t w[WL_PATH], o[WL_PATH];
    if (!g_writeGame[0] || !to_wide(path, w))
        return path;
    return to_ansi(ov_read(w, o), w, path, buf, size);
}

static const char *ov_writeA(const char *path, int keep, char *buf, size_t size)
{
    wchar_t w[WL_PATH], o[WL_PATH];
    if (!g_writeGame[0] || !to_wide(path, w))
        return path;
    return to_ansi(ov_write(w, keep, o), w, path, buf, size);
}

static const char *ov_createA(const char *path, DWORD *access, DWORD *disp, char *buf, size_t size)
{
    wchar_t w[WL_PATH], o[WL_PATH];
    if (!g_writeGame[0] || !to_wide(path, w))
        return path;
    return to_ansi(ov_create(w, access, disp, o), w, path, buf, size);
}

// A write folder that cannot be written: a write on a disk outside it refused, the game's (a path
// the write folder leaves alone) and windowsloader's own (its settings, a board's NVRAM, a call
// made while busy) alike; devices and pipes let by, the agent's pictures too. The first ones logged
static int refused(const wchar_t *path, const char *what)
{
    if (!g_writeDenied || g_writeAllowed)
        return 0;
    wchar_t full[WL_PATH], unc[WL_PATH];
    if (!path) // GetPrivateProfile's NULL: win.ini, in Windows' folder
    {
        if (!GetWindowsDirectoryW(full, WL_PATH) || wcscat_s(full, WL_PATH, L"\\win.ini"))
            return 0;
    }
    else if (!path[0])
        return 0;
    else
    {
        DWORD n = GetFullPathNameW(path, WL_PATH, full, NULL);
        if (!n)
            return 0;
        if (n >= WL_PATH) // too long to tell where it is: not in the write folder, refused
        {
            SetLastError(ERROR_ACCESS_DENIED);
            return 1;
        }
    }
    const wchar_t *disk = full;
    if (!wcsncmp(full, L"\\\\?\\UNC\\", 8) && swprintf(unc, WL_PATH, L"\\\\%s", full + 8) > 0)
        disk = unc;
    else if (!wcsncmp(full, L"\\\\?\\", 4) && iswalpha(full[4]) && full[5] == L':')
        disk = full + 4;
    else if (full[0] == L'\\' && full[1] == L'\\' && (full[2] == L'.' || full[2] == L'?'))
        return 0; // a device, a pipe
    if (inside(disk, g_writeRoot) || (g_tempGame[0] && inside(disk, g_tempGame)))
        return 0;
    // Each path once (the files to name in TEMP_WRITES for a game that stops without them)
    static unsigned g_seen[256];
    static volatile LONG seen, logged;
    unsigned hash = 2166136261u;
    for (const wchar_t *c = disk; *c; c++)
        hash = (hash ^ (unsigned)towlower(*c)) * 16777619u;
    int known = 0;
    LONG n = seen < 256 ? seen : 256;
    for (LONG i = 0; i < n && !known; i++)
        known = g_seen[i] == hash;
    if (!known && InterlockedIncrement(&logged) <= 300)
    {
        LONG at = InterlockedIncrement(&seen) - 1;
        if (at < 256)
            g_seen[at] = hash;
        char u[WL_PATH * 2];
        wl_log("files: %s \"%s\" refused: the write folder cannot be written, nothing is written elsewhere", what, wl_u8(disk, u, sizeof u));
    }
    SetLastError(ERROR_ACCESS_DENIED);
    return 1;
}

static int refusedA(const char *path, const char *what)
{
    wchar_t w[WL_PATH];
    if (!g_writeDenied)
        return 0;
    return path ? to_wide(path, w) && refused(w, what) : refused(NULL, what);
}

int wl_files_write_refused(const wchar_t *path)
{
    return refused(path, "windowsloader's write of");
}

// CreateFile's that writes: write access, or a file made
static int create_writes(const wchar_t *path, DWORD access, DWORD disp)
{
    return (access & (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_ATTRIBUTES | FILE_WRITE_EA | DELETE)) ||
           disp == CREATE_NEW || disp == CREATE_ALWAYS || disp == TRUNCATE_EXISTING || (disp == OPEN_ALWAYS && attributes(path) == INVALID_FILE_ATTRIBUTES);
}

// An .ini file named alone ("game.ini") is the Windows folder's to GetPrivateProfile*: left alone
static int ini_has_folder(const wchar_t *file)
{
    return file && (wcschr(file, L'\\') || wcschr(file, L'/') || (file[0] && file[1] == L':'));
}

static int ini_has_folderA(const char *file)
{
    return file && (strchr(file, '\\') || strchr(file, '/') || (file[0] && file[1] == ':'));
}

// A folder's listing joining both places (FindFirstFile*): its entries, the write folder's first.
// Its handle is the list's address; FindNextFile and FindClose know it
struct MergedFind
{
    int count, next;
    WIN32_FIND_DATAW items[1];
};

static SRWLOCK g_findLock = SRWLOCK_INIT;
static MergedFind *g_finds[64];

static int find_is_ours(HANDLE h)
{
    int ours = 0;
    AcquireSRWLockShared(&g_findLock);
    for (int i = 0; i < 64 && !ours; i++)
        ours = g_finds[i] && (HANDLE)g_finds[i] == h;
    ReleaseSRWLockShared(&g_findLock);
    return ours;
}

static void find_add(WIN32_FIND_DATAW **items, int *count, int *size, const WIN32_FIND_DATAW *d)
{
    for (int i = 0; i < *count; i++)
        if (!_wcsicmp((*items)[i].cFileName, d->cFileName))
            return;
    if (*count == *size)
    {
        int grown = *size ? *size * 2 : 32;
        WIN32_FIND_DATAW *more = (WIN32_FIND_DATAW *)realloc(*items, grown * sizeof(WIN32_FIND_DATAW));
        if (!more)
            return;
        *items = more;
        *size = grown;
    }
    (*items)[(*count)++] = *d;
}

// gone: the pattern's folder (its full path) when files removed there (gone_in) are to be left out
static void find_list(const wchar_t *pattern, WIN32_FIND_DATAW **items, int *count, int *size, const wchar_t *gone)
{
    WIN32_FIND_DATAW d;
    wchar_t p[WL_PATH];
    wl_busy_enter();
    HANDLE h = FindFirstFileW(pattern, &d);
    if (h != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!gone || swprintf(p, WL_PATH, L"%s\\%s", gone, d.cFileName) < 0 || !gone_has(p))
                find_add(items, count, size, &d);
        } while (FindNextFileW(h, &d));
        FindClose(h);
    }
    wl_busy_leave();
}

// NULL when the pattern's folder has nothing in the write folder (the call goes on as it is), else
// the merged listing's handle (INVALID_HANDLE_VALUE, ERROR_FILE_NOT_FOUND, when both are empty)
static HANDLE merged_find(const wchar_t *pattern, WIN32_FIND_DATAW *first)
{
    wchar_t full[WL_PATH], over[WL_PATH], dir[WL_PATH], firstDir[WL_PATH];
    if (!overlay_path(pattern, full, over))
        return NULL;
    wcscpy_s(dir, WL_PATH, over);
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (slash)
        *slash = 0;
    wcscpy_s(firstDir, WL_PATH, full);
    slash = wcsrchr(firstDir, L'\\');
    if (slash)
        *slash = 0;
    // a file removed there (gone_add) left out of the first place's listing, even with nothing in
    // the write folder
    int gone = slash && gone_in(firstDir);
    if (!gone && !is_dir(attributes(dir)))
        return NULL;
    WIN32_FIND_DATAW *items = NULL;
    int count = 0, size = 0;
    find_list(over, &items, &count, &size, NULL);
    find_list(full, &items, &count, &size, gone ? firstDir : NULL);
    if (!count)
    {
        free(items);
        SetLastError(ERROR_FILE_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    MergedFind *m = (MergedFind *)malloc(sizeof(MergedFind) + (count - 1) * sizeof(WIN32_FIND_DATAW));
    int slot = -1;
    AcquireSRWLockExclusive(&g_findLock);
    for (int i = 0; i < 64 && slot < 0 && m; i++)
        if (!g_finds[i])
            slot = i;
    if (slot >= 0)
        g_finds[slot] = m;
    ReleaseSRWLockExclusive(&g_findLock);
    if (slot < 0) // no room: the first place's listing alone
    {
        free(m);
        free(items);
        return NULL;
    }
    memcpy(m->items, items, count * sizeof(WIN32_FIND_DATAW));
    free(items);
    m->count = count;
    m->next = 1;
    *first = m->items[0];
    return (HANDLE)m;
}

static void find_data_ansi(const WIN32_FIND_DATAW *w, WIN32_FIND_DATAA *a)
{
    memcpy(a, w, offsetof(WIN32_FIND_DATAW, cFileName));
    WideCharToMultiByte(CP_ACP, 0, w->cFileName, -1, a->cFileName, MAX_PATH, NULL, NULL);
    WideCharToMultiByte(CP_ACP, 0, w->cAlternateFileName, -1, a->cAlternateFileName, 14, NULL, NULL);
}

// The next entry of a merged listing: 0 at its end (ERROR_NO_MORE_FILES)
static int merged_next(HANDLE h, WIN32_FIND_DATAW *out)
{
    MergedFind *m = (MergedFind *)h;
    if (m->next >= m->count)
    {
        SetLastError(ERROR_NO_MORE_FILES);
        return 0;
    }
    *out = m->items[m->next++];
    return 1;
}

static void merged_close(HANDLE h)
{
    AcquireSRWLockExclusive(&g_findLock);
    for (int i = 0; i < 64; i++)
        if ((HANDLE)g_finds[i] == h)
            g_finds[i] = NULL;
    ReleaseSRWLockExclusive(&g_findLock);
    free(h);
}

// ------------------------------------------------------------------------------
// CreateFile / ReadFile / WriteFile / CloseHandle
// ------------------------------------------------------------------------------

static void on_create(const char *path, DWORD access, DWORD disp, DWORD flags, HANDLE h, DWORD err, const void *caller)
{
    // The file filtered whoever opens it: the game's C library (msvcr*.dll) is outside its folder
    filter_track(path, access, h);
    // Devices opened by Windows itself (DirectInput scanning the joysticks) are not the cabinet's
    if (wl_is_system_caller(caller))
        return;
    cap_track(path, h);
    int device = wl_dev_is_device_path(path);
    if (!device && !file_event())
        return;

    char res[48], where[128];
    const char *rw = (access & (GENERIC_READ | GENERIC_ALL | FILE_READ_DATA)) && (access & (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA)) ? "rw"
                     : access & (GENERIC_WRITE | FILE_WRITE_DATA | FILE_APPEND_DATA)                                                             ? "w"
                     : access & (GENERIC_READ | FILE_READ_DATA)                                                                                  ? "r"
                                                                                                                                                 : "-";
    wl_log("CreateFile%s \"%s\" %s %s flags=0x%lx -> %s [%s]", device ? " (device)" : "", path, rw, disposition(disp), flags,
           result(h, err, res, sizeof res), wl_where(caller, where, sizeof where));
    if (device && h != INVALID_HANDLE_VALUE)
        wl_dev_track(h, path);
}

static HANDLE open_vdev(const WlVirtualDevice *device, const char *path, const void *caller)
{
    HANDLE h = wl_vdev_open(device);
    char where[128];
    if (h == INVALID_HANDLE_VALUE)
    {
        DWORD err = GetLastError();
        static int logged;
        if (logged++ < 20)
            wl_log("CreateFile \"%s\" -> error %lu (emulated, open already) [%s]", path, err, wl_where(caller, where, sizeof where));
        SetLastError(err);
        return h;
    }
    wl_log("CreateFile \"%s\" -> %p (emulated) [%s]", path, h, wl_where(caller, where, sizeof where));
    wl_dev_track(h, path);
    return h;
}

static HANDLE open_vhid(const char *path, const void *caller)
{
    HANDLE h = wl_vhid_open();
    char where[128];
    wl_log("CreateFile \"%s\" -> %p (emulated board) [%s]", path, h, wl_where(caller, where, sizeof where));
    return h;
}

// A serial or parallel port windowsloader does not emulate is refused to the game, as if missing:
// the cabinet's are not on the PC, and the PC's own lead elsewhere (a com0com pair to another
// program, a Bluetooth link). Mario Kart Arcade GP DX tries COM0 to COM15.
static int port_refused(const char *path, const void *caller)
{
    if (!path || wl_is_system_caller(caller))
        return 0;
    const char *p = path;
    if (p[0] == '\\' && p[1] == '\\' && (p[2] == '.' || p[2] == '?') && p[3] == '\\')
        p += 4;
    if ((_strnicmp(p, "COM", 3) && _strnicmp(p, "LPT", 3)) || !isdigit((unsigned char)p[3]))
        return 0;
    const char *q = p + 3;
    while (isdigit((unsigned char)*q))
        q++;
    if (*q && !(*q == ':' && !q[1]))
        return 0;
    static volatile LONG logged;
    if (InterlockedIncrement(&logged) <= 20)
    {
        char where[128];
        wl_log("CreateFile \"%s\" refused: not emulated, the PC's own ports are not the cabinet's [%s]", path, wl_where(caller, where, sizeof where));
    }
    SetLastError(ERROR_FILE_NOT_FOUND);
    return 1;
}

static HANDLE(WINAPI *oCreateFileA)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);

// A port passed through to a real board (vdev.cpp): the PC's port the settings name is opened
static HANDLE open_real_port(const char *path, const char *real, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags,
                             HANDLE tmpl, const void *caller)
{
    wl_busy_enter();
    HANDLE h = oCreateFileA(real, access, share, sa, disp, flags, tmpl);
    DWORD err = GetLastError();
    wl_busy_leave();
    char where[128];
    wl_log("CreateFile \"%s\" -> %s: %p (passthrough, error %lu) [%s]", path, real, h, h == INVALID_HANDLE_VALUE ? err : 0, wl_where(caller, where, sizeof where));
    SetLastError(err);
    return h;
}

// A file the game only reads, opened for itself alone (share 0: Drift's and SuperCars' movies,
// shared\movies\avi\*.rta): shared for reading, so that two cabinets of a link on one PC (the same
// game's folder) both open it (else error 32, and the game crashes); it is not written anyway
static DWORD read_share(DWORD access, DWORD share, DWORD disp)
{
    const DWORD writes = GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA | DELETE | WRITE_DAC | WRITE_OWNER;
    return !share && disp == OPEN_EXISTING && (access & (GENERIC_READ | FILE_READ_DATA)) && !(access & writes) ? FILE_SHARE_READ : share;
}

static HANDLE WINAPI hCreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE tmpl)
{
    int nested = wl_busy();
    if (!nested && wl_vhid_is_path(name))
        return open_vhid(name, WL_CALLER);
    const char *real = nested ? NULL : wl_vdev_real_port(name);
    if (real)
        return open_real_port(name, real, access, share, sa, disp, flags, tmpl, WL_CALLER);
    const WlVirtualDevice *vdev = nested ? NULL : wl_vdev_by_path(name);
    if (vdev)
        return open_vdev(vdev, name, WL_CALLER);
    if (!nested && port_refused(name, WL_CALLER))
        return INVALID_HANDLE_VALUE;
    char rbuf[MAX_PATH * 2], obuf[WL_PATH * 2];
    if (!nested)
    {
        name = redir(name, rbuf, sizeof rbuf);
        if (name == rbuf)
            redirected_parentsA(name, disp);
        name = ov_createA(name, &access, &disp, obuf, sizeof obuf);
    }
    wchar_t wname[WL_PATH];
    if (g_writeDenied && name && to_wide(name, wname) && create_writes(wname, access, disp) && refused(wname, "CreateFile"))
        return INVALID_HANDLE_VALUE;
    if (!nested)
        share = read_share(access, share, disp);
    wl_busy_enter();
    HANDLE h = oCreateFileA(name, access, share, sa, disp, flags, tmpl);
    wl_busy_leave();
    DWORD err = GetLastError();
    if (!nested && name)
        on_create(name, access, disp, flags, h, err, WL_CALLER);
    SetLastError(err);
    return h;
}

static HANDLE(WINAPI *oCreateFileW)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static HANDLE WINAPI hCreateFileW(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE tmpl)
{
    int nested = wl_busy();
    if (!nested && name && wl_vhid_active())
    {
        char path[MAX_PATH * 2];
        if (wl_vhid_is_path(wl_u8(name, path, sizeof path)))
            return open_vhid(path, WL_CALLER);
    }
    if (!nested && name)
    {
        char path[MAX_PATH * 2];
        const WlVirtualDevice *vdev = wl_vdev_by_path(wl_u8(name, path, sizeof path));
        if (vdev)
            return open_vdev(vdev, path, WL_CALLER);
        const char *real = wl_vdev_real_port(path);
        if (real)
            return open_real_port(path, real, access, share, sa, disp, flags, tmpl, WL_CALLER);
        if (port_refused(path, WL_CALLER))
            return INVALID_HANDLE_VALUE;
    }
    wchar_t rbuf[MAX_PATH * 2], obuf[WL_PATH];
    if (!nested)
    {
        name = redirW(name, rbuf, MAX_PATH * 2);
        if (name == rbuf)
            redirected_parents(name, disp);
        if (g_writeGame[0])
            name = ov_create(name, &access, &disp, obuf);
    }
    if (g_writeDenied && name && create_writes(name, access, disp) && refused(name, "CreateFile"))
        return INVALID_HANDLE_VALUE;
    wl_busy_enter();
    if (!nested)
        share = read_share(access, share, disp);
    HANDLE h = oCreateFileW(name, access, share, sa, disp, flags, tmpl);
    wl_busy_leave();
    DWORD err = GetLastError();
    if (!nested && name)
    {
        char path[MAX_PATH * 2];
        on_create(wl_u8(name, path, sizeof path), access, disp, flags, h, err, WL_CALLER);
    }
    SetLastError(err);
    return h;
}

// KERNELBASE's CreateFileW and CreateFileA, where kernel32's and Windows' own DLLs open their files:
// a file Windows opens for the game past the hooks above (winmm's mmioOpen and PlaySound, OpenFile,
// _lopen: Battle Gear 4 Tuned's music, "E:\data\Sound\Bgm\*.wav", E:\ being its folder) taken from
// the redirected folder, as the game's own opens are. Only a redirected path is changed (and then
// written in the write folder, as above); the game's own calls come here nested, untouched.
static HANDLE(WINAPI *oBaseCreateFileW)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static HANDLE(WINAPI *oBaseCreateFileA)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);

static void log_base(const wchar_t *from, const wchar_t *to, HANDLE h, DWORD err, const void *caller)
{
    static volatile LONG logged;
    if (InterlockedIncrement(&logged) > 50)
        return;
    char a[WL_PATH * 2], b[WL_PATH * 2], where[128];
    wl_log("files: \"%s\" opened by Windows for the game, from \"%s\" -> %s (error %lu) [%s]", wl_u8(from, a, sizeof a), wl_u8(to, b, sizeof b),
           h != INVALID_HANDLE_VALUE ? "ok" : "failed", h != INVALID_HANDLE_VALUE ? 0 : err, wl_where(caller, where, sizeof where));
}

static HANDLE base_open(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE tmpl,
                        const void *caller)
{
    wchar_t rbuf[MAX_PATH * 2], obuf[WL_PATH];
    const wchar_t *path = redirW(name, rbuf, MAX_PATH * 2);
    if (path == name)
        return NULL; // not redirected: the caller opens it as it is
    if (g_writeGame[0])
        path = ov_create(path, &access, &disp, obuf);
    if (g_writeDenied && create_writes(path, access, disp) && refused(path, "CreateFile"))
        return INVALID_HANDLE_VALUE;
    HANDLE h = oBaseCreateFileW(path, access, share, sa, disp, flags, tmpl);
    DWORD err = GetLastError();
    log_base(name, path, h, err, caller);
    SetLastError(err);
    return h;
}

// Whether code at addr is the C runtime of Visual Studio 2015 and later, which a game built with
// it calls for its files (fopen, rename, remove, _findfirst...) and which calls KERNELBASE directly,
// past kernel32's hooks: its calls are the game's. The modules seen kept (by their base)
static int crt_caller(const void *addr)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (!addr || !VirtualQuery(addr, &mbi, sizeof mbi) || mbi.Type != MEM_IMAGE || !mbi.AllocationBase)
        return 0;
    static struct
    {
        void *base;
        int crt;
    } seen[256];
    static volatile LONG count;
    LONG n = count;
    for (LONG i = 0; i < n && i < 256; i++)
        if (seen[i].base == mbi.AllocationBase)
            return seen[i].crt;
    wchar_t path[MAX_PATH];
    DWORD len = GetModuleFileNameW((HMODULE)mbi.AllocationBase, path, MAX_PATH);
    if (!len || len >= MAX_PATH)
        return 0;
    const wchar_t *base = wcsrchr(path, L'\\');
    base = base ? base + 1 : path;
    static const wchar_t *const crts[] = {L"ucrtbase", L"msvcp140", L"vcruntime140", L"concrt140"};
    int crt = 0;
    for (int i = 0; i < (int)(sizeof crts / sizeof crts[0]) && !crt; i++)
        crt = !_wcsnicmp(base, crts[i], wcslen(crts[i]));
    LONG slot = InterlockedIncrement(&count) - 1;
    if (slot < 256)
    {
        seen[slot].crt = crt;
        seen[slot].base = mbi.AllocationBase;
    }
    if (crt)
    {
        char u[MAX_PATH * 2];
        wl_log("files: %s's file calls (KERNELBASE's) treated as the game's", wl_u8(path, u, sizeof u));
    }
    return crt;
}

static HANDLE WINAPI hBaseCreateFileW(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE tmpl)
{
    if (!wl_busy() && crt_caller(WL_CALLER))
        return hCreateFileW(name, access, share, sa, disp, flags, tmpl);
    if (wl_busy() || !name || !g_redirCount)
        return oBaseCreateFileW(name, access, share, sa, disp, flags, tmpl);
    wl_busy_enter();
    HANDLE h = base_open(name, access, share, sa, disp, flags, tmpl, WL_CALLER);
    wl_busy_leave();
    return h ? h : oBaseCreateFileW(name, access, share, sa, disp, flags, tmpl);
}

static HANDLE WINAPI hBaseCreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE tmpl)
{
    wchar_t w[WL_PATH];
    if (wl_busy() || !name || !g_redirCount || !to_wide(name, w))
        return oBaseCreateFileA(name, access, share, sa, disp, flags, tmpl);
    wl_busy_enter();
    HANDLE h = base_open(w, access, share, sa, disp, flags, tmpl, WL_CALLER);
    wl_busy_leave();
    return h ? h : oBaseCreateFileA(name, access, share, sa, disp, flags, tmpl);
}

// What winmm asks before it opens a file (mmioOpen: SearchPath, then the attributes): the same
// redirected path, so it finds the file the open above then takes
static DWORD(WINAPI *oBaseGetFileAttributesW)(LPCWSTR);
static DWORD WINAPI hGetFileAttributesW(LPCWSTR name);

static DWORD WINAPI hBaseGetFileAttributesW(LPCWSTR name)
{
    if (!wl_busy() && crt_caller(WL_CALLER))
        return hGetFileAttributesW(name);
    if (wl_busy() || !name || !g_redirCount)
        return oBaseGetFileAttributesW(name);
    wl_busy_enter();
    wchar_t rbuf[MAX_PATH * 2], obuf[WL_PATH];
    const wchar_t *path = redirW(name, rbuf, MAX_PATH * 2);
    if (path != name)
        path = ov_read(path, obuf);
    DWORD attr = oBaseGetFileAttributesW(path);
    wl_busy_leave();
    return attr;
}

static DWORD(WINAPI *oBaseSearchPathW)(LPCWSTR, LPCWSTR, LPCWSTR, DWORD, LPWSTR, LPWSTR *);
static DWORD WINAPI hBaseSearchPathW(LPCWSTR folders, LPCWSTR name, LPCWSTR ext, DWORD size, LPWSTR out, LPWSTR *part)
{
    if (wl_busy() || !name || !g_redirCount)
        return oBaseSearchPathW(folders, name, ext, size, out, part);
    wl_busy_enter();
    wchar_t rbuf[MAX_PATH * 2], obuf[WL_PATH];
    const wchar_t *path = redirW(name, rbuf, MAX_PATH * 2);
    if (path != name)
        path = ov_read(path, obuf);
    DWORD n = oBaseSearchPathW(folders, path, ext, size, out, part);
    DWORD err = GetLastError();
    if (path != name)
    {
        // mmioOpen then opens the path found, past the redirection: logged here
        static volatile LONG logged;
        if (InterlockedIncrement(&logged) <= 50)
        {
            char a[WL_PATH * 2], b[WL_PATH * 2], where[128];
            wl_log("files: \"%s\" found by Windows for the game at \"%s\" -> %s [%s]", wl_u8(name, a, sizeof a), wl_u8(path, b, sizeof b),
                   n ? "ok" : "missing", wl_where(WL_CALLER, where, sizeof where));
        }
    }
    wl_busy_leave();
    SetLastError(err);
    return n;
}

static BOOL(WINAPI *oReadFile)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
static BOOL WINAPI hReadFile(HANDLE h, LPVOID buf, DWORD size, LPDWORD read, LPOVERLAPPED ov)
{
    int nested = wl_busy();
    if (!nested && wl_vhid_is_handle(h))
        return wl_vhid_read(h, buf, size, read, ov);
    int emulated = !nested && wl_vdev_of(h);
    wl_busy_enter();
    BOOL ok = emulated ? wl_vdev_read(h, buf, size, read, ov) : oReadFile(h, buf, size, read, ov);
    wl_busy_leave();
    if (nested)
        return ok;

    DWORD err = GetLastError();
    DWORD got = ok ? (read ? *read : ov ? (DWORD)ov->InternalHigh : 0) : 0;
    if (got && g_filter && !emulated && filter_has(h))
    {
        LARGE_INTEGER at = {}, zero = {};
        if (ov)
            at.QuadPart = (LONGLONG)ov->Offset | (LONGLONG)ov->OffsetHigh << 32;
        else if (SetFilePointerEx(h, zero, &at, FILE_CURRENT))
            at.QuadPart -= got;
        g_filter((unsigned char *)buf, got, (unsigned long long)at.QuadPart);
    }
    WlDevice d;
    if (!ok && err == ERROR_IO_PENDING)
    {
        if (wl_dev_count(h, WL_DEV_IO, &d))
            wl_log("ReadFile %s (%lu) -> pending", d.name, size);
    }
    else if (!ok || got)
    {
        if (wl_dev_count(h, WL_DEV_IO, &d))
        {
            char prefix[160];
            snprintf(prefix, sizeof prefix, "ReadFile %s (%lu) -> %s %lu:", d.name, size, ok ? "got" : "failed", got);
            wl_log_hex(prefix, buf, got);
        }
    }
    else if (wl_dev_count(h, WL_DEV_EMPTY, &d))
        wl_log("ReadFile %s (%lu) -> nothing", d.name, size);
    SetLastError(err);
    return ok;
}

static BOOL(WINAPI *oWriteFile)(HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED);
static BOOL WINAPI hWriteFile(HANDLE h, LPCVOID buf, DWORD size, LPDWORD written, LPOVERLAPPED ov)
{
    int nested = wl_busy();
    if (!nested && !ov && g_capBytes && cap_write(h, size))
    {
        if (written)
            *written = size;
        return TRUE;
    }
    if (!nested && wl_vhid_is_handle(h))
        return wl_vhid_write(h, buf, size, written, ov);
    int emulated = !nested && wl_vdev_of(h);
    wl_busy_enter();
    BOOL ok = emulated ? wl_vdev_write(h, buf, size, written, ov) : oWriteFile(h, buf, size, written, ov);
    wl_busy_leave();
    if (nested)
        return ok;

    DWORD err = GetLastError();
    WlDevice d;
    if (wl_dev_count(h, WL_DEV_IO, &d))
    {
        char prefix[160];
        snprintf(prefix, sizeof prefix, "WriteFile %s (%lu) -> %s:", d.name, size, ok ? "ok" : err == ERROR_IO_PENDING ? "pending" : "failed");
        wl_log_hex(prefix, buf, size);
    }
    SetLastError(err);
    return ok;
}

static BOOL(WINAPI *oCloseHandle)(HANDLE);
static BOOL WINAPI hCloseHandle(HANDLE h)
{
    int nested = wl_busy();
    WlDevice d;
    // Forget the handle before it is closed: its value can be reused right after
    int was = wl_dev_untrack(h, &d, nested);
    if (!nested && g_capBytes)
        cap_forget(h);
    if (!nested && g_filter)
        filter_forget(h);
    if (was && !nested)
        wl_log("CloseHandle %s", d.name);
    if (!nested && wl_vhid_is_handle(h))
    {
        wl_vhid_forget(h);
        wl_log("CloseHandle %p (emulated board)", h);
    }
    if (!nested && wl_vdev_of(h))
        wl_vdev_forget(h);
    wl_busy_enter();
    BOOL ok = oCloseHandle(h);
    wl_busy_leave();
    return ok;
}

// ------------------------------------------------------------------------------
// Looking for files and folders
// ------------------------------------------------------------------------------

static void on_attributes(const char *path, DWORD attr, const void *caller)
{
    if (wl_is_system_caller(caller) || !file_event())
        return;
    char where[128];
    if (attr == INVALID_FILE_ATTRIBUTES)
        wl_log("GetFileAttributes \"%s\" -> missing [%s]", path, wl_where(caller, where, sizeof where));
    else
        wl_log("GetFileAttributes \"%s\" -> 0x%lx%s [%s]", path, attr, attr & FILE_ATTRIBUTE_DIRECTORY ? " (folder)" : "",
               wl_where(caller, where, sizeof where));
}

static DWORD(WINAPI *oGetFileAttributesA)(LPCSTR);
static DWORD WINAPI hGetFileAttributesA(LPCSTR name)
{
    int nested = wl_busy();
    char rbuf[MAX_PATH * 2], obuf[WL_PATH * 2];
    if (!nested)
        name = ov_readA(redir(name, rbuf, sizeof rbuf), obuf, sizeof obuf);
    wl_busy_enter();
    DWORD attr = oGetFileAttributesA(name);
    wl_busy_leave();
    DWORD err = GetLastError();
    if (!nested && name)
        on_attributes(name, attr, WL_CALLER);
    SetLastError(err);
    return attr;
}

static DWORD(WINAPI *oGetFileAttributesW)(LPCWSTR);
static DWORD WINAPI hGetFileAttributesW(LPCWSTR name)
{
    int nested = wl_busy();
    wchar_t rbuf[MAX_PATH * 2], obuf[WL_PATH];
    if (!nested)
        name = ov_read(redirW(name, rbuf, MAX_PATH * 2), obuf);
    wl_busy_enter();
    DWORD attr = oGetFileAttributesW(name);
    wl_busy_leave();
    DWORD err = GetLastError();
    if (!nested && name)
    {
        char path[MAX_PATH * 2];
        on_attributes(wl_u8(name, path, sizeof path), attr, WL_CALLER);
    }
    SetLastError(err);
    return attr;
}

static HANDLE(WINAPI *oFindFirstFileA)(LPCSTR, LPWIN32_FIND_DATAA);
static HANDLE WINAPI hFindFirstFileA(LPCSTR pattern, LPWIN32_FIND_DATAA data)
{
    int nested = wl_busy();
    char rbuf[MAX_PATH * 2];
    if (!nested)
        pattern = redir(pattern, rbuf, sizeof rbuf);
    // The write folder's and the first place's entries together
    wchar_t w[WL_PATH];
    WIN32_FIND_DATAW wd;
    HANDLE merged = !nested && g_writeGame[0] && to_wide(pattern, w) ? merged_find(w, &wd) : NULL;
    if (merged)
    {
        if (merged != INVALID_HANDLE_VALUE)
            find_data_ansi(&wd, data);
        return merged;
    }
    wl_busy_enter();
    HANDLE h = oFindFirstFileA(pattern, data);
    wl_busy_leave();
    DWORD err = GetLastError();
    if (!nested && pattern && !wl_is_system_caller(WL_CALLER) && file_event())
    {
        char where[128];
        wl_log("FindFirstFile \"%s\" -> %s [%s]", pattern, h == INVALID_HANDLE_VALUE ? "none" : data->cFileName, wl_where(WL_CALLER, where, sizeof where));
    }
    SetLastError(err);
    return h;
}

static HANDLE(WINAPI *oFindFirstFileW)(LPCWSTR, LPWIN32_FIND_DATAW);
static HANDLE WINAPI hFindFirstFileW(LPCWSTR pattern, LPWIN32_FIND_DATAW data)
{
    int nested = wl_busy();
    wchar_t rbuf[MAX_PATH * 2];
    if (!nested)
        pattern = redirW(pattern, rbuf, MAX_PATH * 2);
    HANDLE merged = !nested && g_writeGame[0] && data ? merged_find(pattern, data) : NULL;
    if (merged)
        return merged;
    wl_busy_enter();
    HANDLE h = oFindFirstFileW(pattern, data);
    wl_busy_leave();
    DWORD err = GetLastError();
    if (!nested && pattern && !wl_is_system_caller(WL_CALLER) && file_event())
    {
        char p[MAX_PATH * 2], first[MAX_PATH * 2], where[128];
        wl_log("FindFirstFile \"%s\" -> %s [%s]", wl_u8(pattern, p, sizeof p), h == INVALID_HANDLE_VALUE ? "none" : wl_u8(data->cFileName, first, sizeof first),
               wl_where(WL_CALLER, where, sizeof where));
    }
    SetLastError(err);
    return h;
}

// FindFirstFileEx: kernel32's (Unreal Engine, an older C runtime), and KERNELBASE's for the C runtime
// of Visual Studio 2015 and later (hKbFindFirstFileExW). Redirected, then merged with the write
// folder as FindFirstFile is (its data asked for, no search filter); not logged
static HANDLE(WINAPI *oFindFirstFileExW)(LPCWSTR, FINDEX_INFO_LEVELS, LPVOID, FINDEX_SEARCH_OPS, LPVOID, DWORD);
static HANDLE WINAPI hFindFirstFileExW(LPCWSTR pattern, FINDEX_INFO_LEVELS level, LPVOID data, FINDEX_SEARCH_OPS op, LPVOID filter, DWORD flags)
{
    if (wl_busy())
        return oFindFirstFileExW(pattern, level, data, op, filter, flags);
    wchar_t rbuf[MAX_PATH * 2];
    pattern = redirW(pattern, rbuf, MAX_PATH * 2);
    HANDLE merged = g_writeGame[0] && data && !filter ? merged_find(pattern, (WIN32_FIND_DATAW *)data) : NULL;
    if (merged)
        return merged;
    return oFindFirstFileExW(pattern, level, data, op, filter, flags);
}

// The _findfirst of Visual Studio 2010 to 2013's C runtimes
static HANDLE(WINAPI *oFindFirstFileExA)(LPCSTR, FINDEX_INFO_LEVELS, LPVOID, FINDEX_SEARCH_OPS, LPVOID, DWORD);
static HANDLE WINAPI hFindFirstFileExA(LPCSTR pattern, FINDEX_INFO_LEVELS level, LPVOID data, FINDEX_SEARCH_OPS op, LPVOID filter, DWORD flags)
{
    if (wl_busy())
        return oFindFirstFileExA(pattern, level, data, op, filter, flags);
    char rbuf[MAX_PATH * 2];
    pattern = redir(pattern, rbuf, sizeof rbuf);
    wchar_t w[WL_PATH];
    WIN32_FIND_DATAW wd;
    HANDLE merged = g_writeGame[0] && data && !filter && to_wide(pattern, w) ? merged_find(w, &wd) : NULL;
    if (merged)
    {
        if (merged != INVALID_HANDLE_VALUE)
            find_data_ansi(&wd, (WIN32_FIND_DATAA *)data);
        return merged;
    }
    return oFindFirstFileExA(pattern, level, data, op, filter, flags);
}

static BOOL(WINAPI *oFindNextFileA)(HANDLE, LPWIN32_FIND_DATAA);
static BOOL WINAPI hFindNextFileA(HANDLE h, LPWIN32_FIND_DATAA data)
{
    if (!g_writeGame[0] || !find_is_ours(h))
        return oFindNextFileA(h, data);
    WIN32_FIND_DATAW wd;
    if (!merged_next(h, &wd))
        return FALSE;
    find_data_ansi(&wd, data);
    return TRUE;
}

static BOOL(WINAPI *oFindNextFileW)(HANDLE, LPWIN32_FIND_DATAW);
static BOOL WINAPI hFindNextFileW(HANDLE h, LPWIN32_FIND_DATAW data)
{
    if (!g_writeGame[0] || !find_is_ours(h))
        return oFindNextFileW(h, data);
    return merged_next(h, data);
}

static BOOL(WINAPI *oFindClose)(HANDLE);
static BOOL WINAPI hFindClose(HANDLE h)
{
    if (!g_writeGame[0] || !find_is_ours(h))
        return oFindClose(h);
    merged_close(h);
    return TRUE;
}

// A folder made: in the write folder, unless it is already somewhere
static BOOL make_folder_over(const wchar_t *path, BOOL *done)
{
    wchar_t full[WL_PATH], over[WL_PATH];
    if (!overlay_path(path, full, over))
        return FALSE;
    if (attributes(over) != INVALID_FILE_ATTRIBUTES || attributes(full) != INVALID_FILE_ATTRIBUTES)
    {
        SetLastError(ERROR_ALREADY_EXISTS);
        *done = FALSE;
        return TRUE;
    }
    *done = make_dirs(over);
    SetLastError(*done ? 0 : ERROR_PATH_NOT_FOUND);
    return TRUE;
}

static BOOL(WINAPI *oCreateDirectoryA)(LPCSTR, LPSECURITY_ATTRIBUTES);
static BOOL WINAPI hCreateDirectoryA(LPCSTR path, LPSECURITY_ATTRIBUTES sa)
{
    int nested = wl_busy();
    char rbuf[MAX_PATH * 2];
    if (!nested)
        path = redir(path, rbuf, sizeof rbuf);
    wchar_t w[WL_PATH];
    BOOL ok;
    if (nested || !g_writeGame[0] || !to_wide(path, w) || !make_folder_over(w, &ok))
    {
        if (refusedA(path, "CreateDirectory"))
        {
            ok = FALSE;
            if (to_wide(path, w) && is_dir(attributes(w)))
                SetLastError(ERROR_ALREADY_EXISTS);
        }
        else
        {
            wl_busy_enter();
            ok = oCreateDirectoryA(path, sa);
            wl_busy_leave();
        }
    }
    DWORD err = GetLastError();
    if (!nested && path && !wl_is_system_caller(WL_CALLER) && file_event())
        wl_log("CreateDirectory \"%s\" -> %s", path, ok ? "ok" : err == ERROR_ALREADY_EXISTS ? "exists" : "failed");
    SetLastError(err);
    return ok;
}

static BOOL(WINAPI *oCreateDirectoryW)(LPCWSTR, LPSECURITY_ATTRIBUTES);
static BOOL WINAPI hCreateDirectoryW(LPCWSTR path, LPSECURITY_ATTRIBUTES sa)
{
    int nested = wl_busy();
    wchar_t rbuf[MAX_PATH * 2];
    if (!nested)
        path = redirW(path, rbuf, MAX_PATH * 2);
    BOOL ok;
    if (nested || !g_writeGame[0] || !make_folder_over(path, &ok))
    {
        if (refused(path, "CreateDirectory"))
        {
            ok = FALSE;
            if (is_dir(attributes(path)))
                SetLastError(ERROR_ALREADY_EXISTS);
        }
        else
        {
            wl_busy_enter();
            ok = oCreateDirectoryW(path, sa);
            wl_busy_leave();
        }
    }
    DWORD err = GetLastError();
    if (!nested && path && !wl_is_system_caller(WL_CALLER) && file_event())
    {
        char p[MAX_PATH * 2];
        wl_log("CreateDirectory \"%s\" -> %s", wl_u8(path, p, sizeof p), ok ? "ok" : err == ERROR_ALREADY_EXISTS ? "exists" : "failed");
    }
    SetLastError(err);
    return ok;
}

// The shell's, a path and all its folders: shell32 calls CreateDirectoryW itself, as a system
// caller, so the path is redirected here (an ALLS's amdaemon makes Y:\SDDS so)
static int(WINAPI *oSHCreateDirectoryExW)(HWND, LPCWSTR, const SECURITY_ATTRIBUTES *);
static int WINAPI hSHCreateDirectoryExW(HWND wnd, LPCWSTR path, const SECURITY_ATTRIBUTES *sa)
{
    int nested = wl_busy();
    wchar_t rbuf[MAX_PATH * 2], full[WL_PATH], over[WL_PATH];
    if (!nested)
        path = redirW(path, rbuf, MAX_PATH * 2);
    if (!nested && overlay_path(path, full, over))
    {
        if (attributes(over) != INVALID_FILE_ATTRIBUTES || attributes(full) != INVALID_FILE_ATTRIBUTES)
            return ERROR_ALREADY_EXISTS;
        return make_dirs(over) ? ERROR_SUCCESS : ERROR_PATH_NOT_FOUND;
    }
    if (refused(path, "SHCreateDirectoryEx"))
        return is_dir(attributes(path)) ? ERROR_ALREADY_EXISTS : ERROR_ACCESS_DENIED;
    int r = oSHCreateDirectoryExW(wnd, path, sa);
    if (!nested && path && !wl_is_system_caller(WL_CALLER) && file_event())
    {
        char p[MAX_PATH * 2];
        wl_log("SHCreateDirectoryEx \"%s\" -> %d", wl_u8(path, p, sizeof p), r);
    }
    return r;
}

// ------------------------------------------------------------------------------
// .ini files (GetPrivateProfile*)
// ------------------------------------------------------------------------------

static WlIniOverride g_iniOverride;

void wl_files_set_ini_override(WlIniOverride fn)
{
    g_iniOverride = fn;
}

// The module's value for this key, 0 when the game's file keeps its say
static int ini_override(const char *file, const char *app, const char *key, char *value, size_t size)
{
    return g_iniOverride && file && app && key && g_iniOverride(file, app, key, value, size);
}

static DWORD(WINAPI *oGetPrivateProfileStringA)(LPCSTR, LPCSTR, LPCSTR, LPSTR, DWORD, LPCSTR);
static DWORD(WINAPI *oGetPrivateProfileStringW)(LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR, DWORD, LPCWSTR);
static UINT(WINAPI *oGetPrivateProfileIntW)(LPCWSTR, LPCWSTR, INT, LPCWSTR);
static BOOL(WINAPI *oWritePrivateProfileStringW)(LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR);

// The write folder's .ini of an ANSI call: its path is long (\\?\), which only the profile calls'
// W versions take; NULL when the file is not there
static const wchar_t *ini_overA(const char *file, int write, wchar_t *w, wchar_t *over)
{
    if (!g_writeGame[0] || !ini_has_folderA(file) || !to_wide(file, w))
        return NULL;
    const wchar_t *mapped = write ? ov_write(w, 1, over) : ov_read(w, over);
    return mapped == w ? NULL : mapped;
}

// An ANSI text as the W calls want it, NULL kept
static const wchar_t *wide_of(const char *s, wchar_t *buf, int size)
{
    if (!s)
        return NULL;
    if (!MultiByteToWideChar(CP_ACP, 0, s, -1, buf, size))
        buf[0] = 0;
    return buf;
}

static DWORD WINAPI hGetPrivateProfileStringA(LPCSTR app, LPCSTR key, LPCSTR def, LPSTR ret, DWORD size, LPCSTR file)
{
    int nested = wl_busy();
    char rbuf[MAX_PATH * 2];
    if (!nested)
        file = redir(file, rbuf, sizeof rbuf);
    wchar_t w[WL_PATH], wover[WL_PATH];
    const wchar_t *mapped = nested ? NULL : ini_overA(file, 0, w, wover);
    DWORD n;
    wl_busy_enter();
    if (mapped && ret && size)
    {
        wchar_t a[256], k[256], d[1024];
        wchar_t *r = (wchar_t *)malloc(size * sizeof(wchar_t));
        n = r ? oGetPrivateProfileStringW(wide_of(app, a, 256), wide_of(key, k, 256), wide_of(def, d, 1024), r, size, mapped) : 0;
        if (!r || !WideCharToMultiByte(CP_ACP, 0, r, (int)n + 1, ret, (int)size, NULL, NULL))
            ret[0] = 0;
        free(r);
    }
    else
        n = oGetPrivateProfileStringA(app, key, def, ret, size, file);
    wl_busy_leave();
    char over[256];
    if (!nested && ret && size && ini_override(file, app, key, over, sizeof over))
    {
        wl_log("ini %s: [%s] %s = \"%s\" from windowsloader (the file says \"%s\")", file, app, key, over, ret);
        lstrcpynA(ret, over, (int)size);
        return (DWORD)strlen(ret);
    }
    if (!nested && !wl_is_system_caller(WL_CALLER) && file_event())
    {
        if (!app || !key)
            wl_log("ini %s: list of %s%s%s", file ? file : "(win.ini)", app ? "keys in [" : "sections", app ? app : "", app ? "]" : "");
        else
            wl_log("ini %s: [%s] %s = \"%s\" (default \"%s\")", file ? file : "(win.ini)", app, key, ret && size ? ret : "", def ? def : "");
    }
    return n;
}

static DWORD WINAPI hGetPrivateProfileStringW(LPCWSTR app, LPCWSTR key, LPCWSTR def, LPWSTR ret, DWORD size, LPCWSTR file)
{
    int nested = wl_busy();
    wchar_t rbuf[MAX_PATH * 2], obuf[WL_PATH];
    if (!nested)
        file = redirW(file, rbuf, MAX_PATH * 2);
    if (!nested && ini_has_folder(file))
        file = ov_read(file, obuf);
    wl_busy_enter();
    DWORD n = oGetPrivateProfileStringW(app, key, def, ret, size, file);
    wl_busy_leave();
    if (!nested && app && key && !wl_is_system_caller(WL_CALLER) && file_event())
    {
        char f[MAX_PATH * 2], a[128], k[128], v[512], d[256];
        wl_log("ini %s: [%s] %s = \"%s\" (default \"%s\")", file ? wl_u8(file, f, sizeof f) : "(win.ini)", wl_u8(app, a, sizeof a), wl_u8(key, k, sizeof k),
               ret && size ? wl_u8(ret, v, sizeof v) : "", def ? wl_u8(def, d, sizeof d) : "");
    }
    return n;
}

static UINT(WINAPI *oGetPrivateProfileIntA)(LPCSTR, LPCSTR, INT, LPCSTR);
static UINT WINAPI hGetPrivateProfileIntA(LPCSTR app, LPCSTR key, INT def, LPCSTR file)
{
    int nested = wl_busy();
    char rbuf[MAX_PATH * 2];
    if (!nested)
        file = redir(file, rbuf, sizeof rbuf);
    wchar_t w[WL_PATH], wover[WL_PATH], a[256], k[256];
    const wchar_t *mapped = nested ? NULL : ini_overA(file, 0, w, wover);
    wl_busy_enter();
    UINT v = mapped ? oGetPrivateProfileIntW(wide_of(app, a, 256), wide_of(key, k, 256), def, mapped) : oGetPrivateProfileIntA(app, key, def, file);
    wl_busy_leave();
    char over[64];
    if (!nested && ini_override(file, app, key, over, sizeof over))
    {
        wl_log("ini %s: [%s] %s = %s from windowsloader (the file says %u)", file, app, key, over, v);
        return (UINT)atoi(over);
    }
    if (!nested && !wl_is_system_caller(WL_CALLER) && file_event())
        wl_log("ini %s: [%s] %s = %u (default %d)", file ? file : "(win.ini)", app ? app : "", key ? key : "", v, def);
    return v;
}

static UINT WINAPI hGetPrivateProfileIntW(LPCWSTR app, LPCWSTR key, INT def, LPCWSTR file)
{
    int nested = wl_busy();
    wchar_t rbuf[MAX_PATH * 2], obuf[WL_PATH];
    if (!nested)
        file = redirW(file, rbuf, MAX_PATH * 2);
    if (!nested && ini_has_folder(file))
        file = ov_read(file, obuf);
    wl_busy_enter();
    UINT v = oGetPrivateProfileIntW(app, key, def, file);
    wl_busy_leave();
    if (!nested && !wl_is_system_caller(WL_CALLER) && file_event())
    {
        char f[MAX_PATH * 2], a[128], k[128];
        wl_log("ini %s: [%s] %s = %u (default %d)", file ? wl_u8(file, f, sizeof f) : "(win.ini)", wl_u8(app, a, sizeof a), wl_u8(key, k, sizeof k), v, def);
    }
    return v;
}

static BOOL(WINAPI *oWritePrivateProfileStringA)(LPCSTR, LPCSTR, LPCSTR, LPCSTR);
static BOOL WINAPI hWritePrivateProfileStringA(LPCSTR app, LPCSTR key, LPCSTR value, LPCSTR file)
{
    int nested = wl_busy();
    char rbuf[MAX_PATH * 2];
    if (!nested)
        file = redir(file, rbuf, sizeof rbuf);
    wchar_t w[WL_PATH], wover[WL_PATH], a[256], k[256], v[2048];
    const wchar_t *mapped = nested ? NULL : ini_overA(file, 1, w, wover);
    if (mapped ? refused(mapped, "WritePrivateProfileString") : refusedA(file, "WritePrivateProfileString"))
        return FALSE;
    wl_busy_enter();
    BOOL ok = mapped ? oWritePrivateProfileStringW(wide_of(app, a, 256), wide_of(key, k, 256), wide_of(value, v, 2048), mapped)
                     : oWritePrivateProfileStringA(app, key, value, file);
    wl_busy_leave();
    if (!nested && !wl_is_system_caller(WL_CALLER) && file_event())
        wl_log("ini write %s: [%s] %s = \"%s\" -> %s", file ? file : "(win.ini)", app ? app : "", key ? key : "(whole section)", value ? value : "(deleted)",
               ok ? "ok" : "failed");
    return ok;
}

static BOOL WINAPI hWritePrivateProfileStringW(LPCWSTR app, LPCWSTR key, LPCWSTR value, LPCWSTR file)
{
    int nested = wl_busy();
    wchar_t rbuf[MAX_PATH * 2], obuf[WL_PATH];
    if (!nested)
        file = redirW(file, rbuf, MAX_PATH * 2);
    if (!nested && ini_has_folder(file))
        file = ov_write(file, 1, obuf);
    if (refused(file, "WritePrivateProfileString"))
        return FALSE;
    wl_busy_enter();
    BOOL ok = oWritePrivateProfileStringW(app, key, value, file);
    wl_busy_leave();
    if (!nested && !wl_is_system_caller(WL_CALLER) && file_event())
    {
        char f[MAX_PATH * 2], a[128], k[128], v[512];
        wl_log("ini write %s: [%s] %s = \"%s\" -> %s", file ? wl_u8(file, f, sizeof f) : "(win.ini)", wl_u8(app, a, sizeof a),
               key ? wl_u8(key, k, sizeof k) : "(whole section)", value ? wl_u8(value, v, sizeof v) : "(deleted)", ok ? "ok" : "failed");
    }
    return ok;
}

// ------------------------------------------------------------------------------
// The other calls taking a path: redirected (wl_files_redirect), and through the write folder
// ------------------------------------------------------------------------------

// A file or a folder removed: the write folder's; one only in its first place stays there, the
// call told done (as in linuxloader). A file's first place, never removed, is missing to the game
// from then on (gone_add). 0 when the path is not the write folder's business
static int remove_over(const wchar_t *path, int folder, BOOL *done)
{
    wchar_t full[WL_PATH], over[WL_PATH];
    if (!g_writeGame[0] || !overlay_path(path, full, over))
        return 0;
    DWORD first = attributes(full);
    int file = !folder && first != INVALID_FILE_ATTRIBUTES && !is_dir(first);
    if (file && gone_has(full))
        first = INVALID_FILE_ATTRIBUTES; // removed already
    if (attributes(over) != INVALID_FILE_ATTRIBUTES)
    {
        wl_busy_enter();
        *done = folder ? RemoveDirectoryW(over) : DeleteFileW(over);
        wl_busy_leave();
        if (*done && file)
            gone_add(full);
    }
    else if (first != INVALID_FILE_ATTRIBUTES)
    {
        *done = TRUE;
        if (file)
            gone_add(full);
    }
    else
    {
        SetLastError(folder ? ERROR_PATH_NOT_FOUND : ERROR_FILE_NOT_FOUND);
        *done = FALSE;
    }
    return 1;
}

// A folder and all it holds copied (inside wl_busy_enter): the destination made, not there yet
static BOOL copy_tree(const wchar_t *from, const wchar_t *to)
{
    if (!CreateDirectoryW(to, NULL))
        return FALSE;
    wchar_t pattern[WL_PATH];
    if (swprintf(pattern, WL_PATH, L"%s\\*", from) < 0)
        return FALSE;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW(pattern, &fd);
    if (f == INVALID_HANDLE_VALUE)
        return TRUE; // empty
    BOOL ok = TRUE;
    do
    {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L".."))
            continue;
        wchar_t a[WL_PATH], b[WL_PATH];
        if (swprintf(a, WL_PATH, L"%s\\%s", from, fd.cFileName) < 0 || swprintf(b, WL_PATH, L"%s\\%s", to, fd.cFileName) < 0)
            ok = FALSE;
        else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            ok &= copy_tree(a, b);
        else
            ok &= CopyFileW(a, b, TRUE);
    } while (ok && FindNextFileW(f, &fd));
    FindClose(f);
    return ok;
}

// A file renamed: from where it is to the write folder; one only in its first place is copied there
// (Mario Kart DX saves its settings as F:\TestMode\testmode_<n>.bin.tmp, then renames it)
static int there_already(const wchar_t *path);
static int move_over(const wchar_t *from, const wchar_t *to, DWORD flags, BOOL *done)
{
    wchar_t full[WL_PATH], over[WL_PATH], toBuf[WL_PATH];
    if (!g_writeGame[0] || !to)
        return 0;
    int fromOver = overlay_path(from, full, over);
    const wchar_t *dest = ov_write(to, 0, toBuf);
    if (!fromOver && dest == to)
        return 0;
    wchar_t fullTo[WL_PATH], overTo[WL_PATH]; // its own name in other capitals: allowed, as Windows does
    int itself = fromOver && overlay_path(to, fullTo, overTo) && !_wcsicmp(full, fullTo);
    if (!(flags & MOVEFILE_REPLACE_EXISTING) && !itself && there_already(to))
    {
        SetLastError(ERROR_ALREADY_EXISTS);
        *done = FALSE;
        return 1;
    }
    // A file removed (gone_add): only the write folder's, where it may be missing
    DWORD first = fromOver ? attributes(full) : INVALID_FILE_ATTRIBUTES;
    int file = first != INVALID_FILE_ATTRIBUTES && !is_dir(first);
    int gone = file && gone_has(full);
    const wchar_t *source = !fromOver ? from : attributes(over) != INVALID_FILE_ATTRIBUTES || gone ? over : full;
    if (refused(dest, "MoveFile") || (source != full && refused(source, "MoveFile")))
    {
        *done = FALSE;
        return 1;
    }
    wl_busy_enter();
    // From its first place: copied, never moved out of it (a folder with all it holds)
    if (fromOver && source == full)
        *done = is_dir(attributes(full)) ? copy_tree(source, dest) : CopyFileW(source, dest, !(flags & MOVEFILE_REPLACE_EXISTING));
    else
        *done = MoveFileExW(source, dest, flags | MOVEFILE_COPY_ALLOWED);
    DWORD err = GetLastError();
    wl_busy_leave();
    // The first place's file, still there: missing to the game, as a file moved away is
    if (*done && file)
        gone_add(full);
    SetLastError(err);
    return 1;
}

static BOOL(WINAPI *oDeleteFileA)(LPCSTR);
static BOOL WINAPI hDeleteFileA(LPCSTR path)
{
    if (wl_busy())
        return refusedA(path, "DeleteFile") ? FALSE : oDeleteFileA(path);
    char rbuf[MAX_PATH * 2];
    path = redir(path, rbuf, sizeof rbuf);
    wchar_t w[WL_PATH];
    BOOL done;
    if (to_wide(path, w) && remove_over(w, 0, &done))
        return done;
    return refusedA(path, "DeleteFile") ? FALSE : oDeleteFileA(path);
}

static BOOL(WINAPI *oDeleteFileW)(LPCWSTR);
static BOOL WINAPI hDeleteFileW(LPCWSTR path)
{
    if (wl_busy())
        return refused(path, "DeleteFile") ? FALSE : oDeleteFileW(path);
    wchar_t rbuf[MAX_PATH * 2];
    path = redirW(path, rbuf, MAX_PATH * 2);
    BOOL done;
    if (remove_over(path, 0, &done))
        return done;
    return refused(path, "DeleteFile") ? FALSE : oDeleteFileW(path);
}

static BOOL(WINAPI *oRemoveDirectoryA)(LPCSTR);
static BOOL WINAPI hRemoveDirectoryA(LPCSTR path)
{
    if (wl_busy())
        return refusedA(path, "RemoveDirectory") ? FALSE : oRemoveDirectoryA(path);
    char rbuf[MAX_PATH * 2];
    path = redir(path, rbuf, sizeof rbuf);
    wchar_t w[WL_PATH];
    BOOL done;
    if (to_wide(path, w) && remove_over(w, 1, &done))
        return done;
    return refusedA(path, "RemoveDirectory") ? FALSE : oRemoveDirectoryA(path);
}

static BOOL(WINAPI *oRemoveDirectoryW)(LPCWSTR);
static BOOL WINAPI hRemoveDirectoryW(LPCWSTR path)
{
    if (wl_busy())
        return refused(path, "RemoveDirectory") ? FALSE : oRemoveDirectoryW(path);
    wchar_t rbuf[MAX_PATH * 2];
    path = redirW(path, rbuf, MAX_PATH * 2);
    BOOL done;
    if (remove_over(path, 1, &done))
        return done;
    return refused(path, "RemoveDirectory") ? FALSE : oRemoveDirectoryW(path);
}

static BOOL(WINAPI *oGetFileAttributesExA)(LPCSTR, GET_FILEEX_INFO_LEVELS, LPVOID);
static BOOL WINAPI hGetFileAttributesExA(LPCSTR path, GET_FILEEX_INFO_LEVELS level, LPVOID info)
{
    if (wl_busy())
        return oGetFileAttributesExA(path, level, info);
    char rbuf[MAX_PATH * 2], obuf[WL_PATH * 2];
    return oGetFileAttributesExA(ov_readA(redir(path, rbuf, sizeof rbuf), obuf, sizeof obuf), level, info);
}

static BOOL(WINAPI *oGetFileAttributesExW)(LPCWSTR, GET_FILEEX_INFO_LEVELS, LPVOID);
static BOOL WINAPI hGetFileAttributesExW(LPCWSTR path, GET_FILEEX_INFO_LEVELS level, LPVOID info)
{
    if (wl_busy())
        return oGetFileAttributesExW(path, level, info);
    wchar_t rbuf[MAX_PATH * 2], obuf[WL_PATH];
    return oGetFileAttributesExW(ov_read(redirW(path, rbuf, MAX_PATH * 2), obuf), level, info);
}

static BOOL(WINAPI *oSetFileAttributesA)(LPCSTR, DWORD);
static BOOL WINAPI hSetFileAttributesA(LPCSTR path, DWORD attr)
{
    if (wl_busy())
        return refusedA(path, "SetFileAttributes") ? FALSE : oSetFileAttributesA(path, attr);
    char rbuf[MAX_PATH * 2], obuf[WL_PATH * 2];
    const char *to = ov_writeA(redir(path, rbuf, sizeof rbuf), 1, obuf, sizeof obuf);
    return refusedA(to, "SetFileAttributes") ? FALSE : oSetFileAttributesA(to, attr);
}

static BOOL(WINAPI *oSetFileAttributesW)(LPCWSTR, DWORD);
static BOOL WINAPI hSetFileAttributesW(LPCWSTR path, DWORD attr)
{
    if (wl_busy())
        return refused(path, "SetFileAttributes") ? FALSE : oSetFileAttributesW(path, attr);
    wchar_t rbuf[MAX_PATH * 2], obuf[WL_PATH];
    const wchar_t *to = ov_write(redirW(path, rbuf, MAX_PATH * 2), 1, obuf);
    return refused(to, "SetFileAttributes") ? FALSE : oSetFileAttributesW(to, attr);
}

// Whether the game has a file at path, in the write folder or in its first place. Asked before a
// copy or a move that must not replace one: made in the write folder, it would hide the first place's
static int there_already(const wchar_t *path)
{
    wchar_t buf[WL_PATH];
    return g_writeGame[0] && attributes(ov_read(path, buf)) != INVALID_FILE_ATTRIBUTES;
}

static BOOL(WINAPI *oCopyFileA)(LPCSTR, LPCSTR, BOOL);
static BOOL WINAPI hCopyFileA(LPCSTR from, LPCSTR to, BOOL failIfExists)
{
    char rfrom[MAX_PATH * 2], rto[MAX_PATH * 2], ofrom[WL_PATH * 2], oto[WL_PATH * 2];
    if (wl_busy())
        return refusedA(to, "CopyFile") ? FALSE : oCopyFileA(from, to, failIfExists);
    to = redir(to, rto, sizeof rto);
    wchar_t w[WL_PATH];
    if (failIfExists && g_writeGame[0] && to_wide(to, w) && there_already(w))
    {
        SetLastError(ERROR_FILE_EXISTS);
        return FALSE;
    }
    const char *dest = ov_writeA(to, 0, oto, sizeof oto);
    if (refusedA(dest, "CopyFile"))
        return FALSE;
    return oCopyFileA(ov_readA(redir(from, rfrom, sizeof rfrom), ofrom, sizeof ofrom), dest, failIfExists);
}

static BOOL(WINAPI *oCopyFileW)(LPCWSTR, LPCWSTR, BOOL);
static BOOL WINAPI hCopyFileW(LPCWSTR from, LPCWSTR to, BOOL failIfExists)
{
    wchar_t rfrom[MAX_PATH * 2], rto[MAX_PATH * 2], ofrom[WL_PATH], oto[WL_PATH];
    if (wl_busy())
        return refused(to, "CopyFile") ? FALSE : oCopyFileW(from, to, failIfExists);
    to = redirW(to, rto, MAX_PATH * 2);
    if (failIfExists && there_already(to))
    {
        SetLastError(ERROR_FILE_EXISTS);
        return FALSE;
    }
    const wchar_t *dest = ov_write(to, 0, oto);
    if (refused(dest, "CopyFile"))
        return FALSE;
    return oCopyFileW(ov_read(redirW(from, rfrom, MAX_PATH * 2), ofrom), dest, failIfExists);
}

// A file renamed: both names redirected, then through the write folder
static BOOL(WINAPI *oMoveFileExA)(LPCSTR, LPCSTR, DWORD);
static BOOL WINAPI hMoveFileExA(LPCSTR from, LPCSTR to, DWORD flags)
{
    char rfrom[MAX_PATH * 2], rto[MAX_PATH * 2];
    if (wl_busy())
        return refusedA(from, "MoveFile") || (to && refusedA(to, "MoveFile")) ? FALSE : oMoveFileExA(from, to, flags);
    from = redir(from, rfrom, sizeof rfrom);
    to = to ? redir(to, rto, sizeof rto) : NULL;
    wchar_t wfrom[WL_PATH], wto[WL_PATH];
    BOOL done;
    if (to && to_wide(from, wfrom) && to_wide(to, wto) && move_over(wfrom, wto, flags, &done))
        return done;
    return refusedA(from, "MoveFile") || (to && refusedA(to, "MoveFile")) ? FALSE : oMoveFileExA(from, to, flags);
}

static BOOL(WINAPI *oMoveFileExW)(LPCWSTR, LPCWSTR, DWORD);
static BOOL WINAPI hMoveFileExW(LPCWSTR from, LPCWSTR to, DWORD flags)
{
    wchar_t rfrom[MAX_PATH * 2], rto[MAX_PATH * 2];
    if (wl_busy())
        return refused(from, "MoveFile") || (to && refused(to, "MoveFile")) ? FALSE : oMoveFileExW(from, to, flags);
    from = redirW(from, rfrom, MAX_PATH * 2);
    to = to ? redirW(to, rto, MAX_PATH * 2) : NULL;
    BOOL done;
    if (move_over(from, to, flags, &done))
        return done;
    return refused(from, "MoveFile") || (to && refused(to, "MoveFile")) ? FALSE : oMoveFileExW(from, to, flags);
}

// A file put in another's place (Unity's Mono saves so: a temporary file, then File.Replace): both in
// the write folder, the first place's copied there first; the replacement, which goes away, never
// taken out of the game's folder
static int replace_over(const wchar_t *replaced, const wchar_t *replacement, const wchar_t *backup, DWORD flags, BOOL *done)
{
    wchar_t full[WL_PATH], over[WL_PATH], destBuf[WL_PATH], sourceBuf[WL_PATH], backupBuf[WL_PATH];
    if (!g_writeGame[0] || !replaced || !replacement)
        return 0;
    int fromOver = overlay_path(replacement, full, over);
    const wchar_t *dest = ov_write(replaced, 1, destBuf);
    if (!fromOver && dest == replaced)
        return 0;
    DWORD first = fromOver ? attributes(full) : INVALID_FILE_ATTRIBUTES;
    int file = first != INVALID_FILE_ATTRIBUTES && !is_dir(first);
    int inPlace = file && !gone_has(full) && attributes(over) == INVALID_FILE_ATTRIBUTES;
    const wchar_t *source = inPlace ? ov_write(replacement, 1, sourceBuf) : fromOver ? over : replacement;
    const wchar_t *bak = backup ? ov_write(backup, 0, backupBuf) : NULL;
    if (refused(dest, "ReplaceFile") || refused(source, "ReplaceFile") || (bak && refused(bak, "ReplaceFile")))
    {
        *done = FALSE;
        return 1;
    }
    wl_busy_enter();
    *done = ReplaceFileW(dest, source, bak, flags, NULL, NULL);
    DWORD err = GetLastError();
    wl_busy_leave();
    // The replacement's first place, still there: gone to the game, as a file moved away is
    if (*done && file && !gone_has(full))
        gone_add(full);
    static volatile LONG logged;
    if (file_event() && InterlockedIncrement(&logged) <= 50)
    {
        char u[WL_PATH * 2], v[WL_PATH * 2];
        wl_log("ReplaceFile \"%s\" by \"%s\" -> %s", wl_u8(dest, u, sizeof u), wl_u8(source, v, sizeof v), *done ? "ok" : "failed");
    }
    SetLastError(err);
    return 1;
}

// Every caller's, Windows' own DLLs included: .NET's File.Replace is one, its temporary file made
// in the write folder by CreateFile
static BOOL(WINAPI *oReplaceFileW)(LPCWSTR, LPCWSTR, LPCWSTR, DWORD, LPVOID, LPVOID);
static int replace_refused(const wchar_t *replaced, const wchar_t *replacement, const wchar_t *backup)
{
    return (replaced && refused(replaced, "ReplaceFile")) || (replacement && refused(replacement, "ReplaceFile")) ||
           (backup && refused(backup, "ReplaceFile"));
}

static BOOL replace_w(LPCWSTR replaced, LPCWSTR replacement, LPCWSTR backup, DWORD flags, LPVOID exclude, LPVOID reserved)
{
    wchar_t r1[MAX_PATH * 2], r2[MAX_PATH * 2], r3[MAX_PATH * 2];
    replaced = redirW(replaced, r1, MAX_PATH * 2);
    replacement = redirW(replacement, r2, MAX_PATH * 2);
    backup = backup ? redirW(backup, r3, MAX_PATH * 2) : NULL;
    BOOL done;
    if (replace_over(replaced, replacement, backup, flags, &done))
        return done;
    return replace_refused(replaced, replacement, backup) ? FALSE : oReplaceFileW(replaced, replacement, backup, flags, exclude, reserved);
}

static BOOL WINAPI hReplaceFileW(LPCWSTR replaced, LPCWSTR replacement, LPCWSTR backup, DWORD flags, LPVOID exclude, LPVOID reserved)
{
    if (wl_busy())
        return replace_refused(replaced, replacement, backup) ? FALSE : oReplaceFileW(replaced, replacement, backup, flags, exclude, reserved);
    return replace_w(replaced, replacement, backup, flags, exclude, reserved);
}

static BOOL(WINAPI *oReplaceFileA)(LPCSTR, LPCSTR, LPCSTR, DWORD, LPVOID, LPVOID);
static BOOL WINAPI hReplaceFileA(LPCSTR replaced, LPCSTR replacement, LPCSTR backup, DWORD flags, LPVOID exclude, LPVOID reserved)
{
    wchar_t w1[WL_PATH], w2[WL_PATH], w3[WL_PATH];
    if (!replaced || !replacement || !to_wide(replaced, w1) || !to_wide(replacement, w2) || (backup && !to_wide(backup, w3)))
        return refusedA(replaced, "ReplaceFile") || refusedA(replacement, "ReplaceFile") || (backup && refusedA(backup, "ReplaceFile"))
                   ? FALSE
                   : oReplaceFileA(replaced, replacement, backup, flags, exclude, reserved);
    if (wl_busy())
        return replace_refused(w1, w2, backup ? w3 : NULL) ? FALSE : oReplaceFileA(replaced, replacement, backup, flags, exclude, reserved);
    return replace_w(w1, w2, backup ? w3 : NULL, flags, exclude, reserved);
}

static BOOL(WINAPI *oMoveFileA)(LPCSTR, LPCSTR);
static BOOL WINAPI hMoveFileA(LPCSTR from, LPCSTR to)
{
    char rfrom[MAX_PATH * 2], rto[MAX_PATH * 2];
    if (wl_busy())
        return refusedA(from, "MoveFile") || refusedA(to, "MoveFile") ? FALSE : oMoveFileA(from, to);
    from = redir(from, rfrom, sizeof rfrom);
    to = redir(to, rto, sizeof rto);
    wchar_t wfrom[WL_PATH], wto[WL_PATH];
    BOOL done;
    if (to_wide(from, wfrom) && to_wide(to, wto) && move_over(wfrom, wto, 0, &done))
        return done;
    return refusedA(from, "MoveFile") || refusedA(to, "MoveFile") ? FALSE : oMoveFileA(from, to);
}

static BOOL(WINAPI *oMoveFileW)(LPCWSTR, LPCWSTR);
static BOOL WINAPI hMoveFileW(LPCWSTR from, LPCWSTR to)
{
    wchar_t rfrom[MAX_PATH * 2], rto[MAX_PATH * 2];
    if (wl_busy())
        return refused(from, "MoveFile") || refused(to, "MoveFile") ? FALSE : oMoveFileW(from, to);
    from = redirW(from, rfrom, MAX_PATH * 2);
    to = redirW(to, rto, MAX_PATH * 2);
    BOOL done;
    if (move_over(from, to, 0, &done))
        return done;
    return refused(from, "MoveFile") || refused(to, "MoveFile") ? FALSE : oMoveFileW(from, to);
}

static BOOL(WINAPI *oSetCurrentDirectoryA)(LPCSTR);
static BOOL WINAPI hSetCurrentDirectoryA(LPCSTR path)
{
    char rbuf[MAX_PATH * 2];
    return oSetCurrentDirectoryA(wl_busy() ? path : redir(path, rbuf, sizeof rbuf));
}

// dbghelp makes the folders itself, past the hooks above (Initial D 8's billing, its
// C:\Documents and Settings\AppUser\temp\)
static BOOL(WINAPI *oMakeSureDirectoryPathExists)(PCSTR);
static BOOL WINAPI hMakeSureDirectoryPathExists(PCSTR path)
{
    char rbuf[MAX_PATH * 2];
    if (wl_busy())
        return refusedA(path, "MakeSureDirectoryPathExists") ? FALSE : oMakeSureDirectoryPathExists(path);
    path = redir(path, rbuf, sizeof rbuf);
    wchar_t w[WL_PATH], buf[WL_PATH];
    if (path && g_writeGame[0] && to_wide(path, w))
    {
        // What follows the last backslash is a file's name, not made
        wchar_t *slash = wcsrchr(w, L'\\');
        if (slash && slash > w && slash[-1] != L':')
        {
            *slash = 0;
            if (is_dir(attributes(ov_read(w, buf))))
                return TRUE;
            const wchar_t *at = ov_write(w, 0, buf);
            if (refused(at, "MakeSureDirectoryPathExists"))
                return FALSE;
            if (at != w)
                return make_dirs(at) ? TRUE : FALSE;
        }
    }
    return refusedA(path, "MakeSureDirectoryPathExists") ? FALSE : oMakeSureDirectoryPathExists(path);
}

// The same KERNELBASE functions, for the C runtime's calls (crt_caller): the game's answers; anything
// else (kernel32, through the hooks above; Windows' own DLLs) as it was
static BOOL(WINAPI *oKbDeleteFileW)(LPCWSTR a);
static BOOL WINAPI hKbDeleteFileW(LPCWSTR a)
{
    return !wl_busy() && crt_caller(WL_CALLER) ? hDeleteFileW(a) : oKbDeleteFileW(a);
}

static BOOL(WINAPI *oKbMoveFileExW)(LPCWSTR a, LPCWSTR b, DWORD c);
static BOOL WINAPI hKbMoveFileExW(LPCWSTR a, LPCWSTR b, DWORD c)
{
    return !wl_busy() && crt_caller(WL_CALLER) ? hMoveFileExW(a, b, c) : oKbMoveFileExW(a, b, c);
}

static BOOL(WINAPI *oKbCreateDirectoryW)(LPCWSTR a, LPSECURITY_ATTRIBUTES b);
static BOOL WINAPI hKbCreateDirectoryW(LPCWSTR a, LPSECURITY_ATTRIBUTES b)
{
    return !wl_busy() && crt_caller(WL_CALLER) ? hCreateDirectoryW(a, b) : oKbCreateDirectoryW(a, b);
}

static BOOL(WINAPI *oKbRemoveDirectoryW)(LPCWSTR a);
static BOOL WINAPI hKbRemoveDirectoryW(LPCWSTR a)
{
    return !wl_busy() && crt_caller(WL_CALLER) ? hRemoveDirectoryW(a) : oKbRemoveDirectoryW(a);
}

static BOOL(WINAPI *oKbGetFileAttributesExW)(LPCWSTR a, GET_FILEEX_INFO_LEVELS b, LPVOID c);
static BOOL WINAPI hKbGetFileAttributesExW(LPCWSTR a, GET_FILEEX_INFO_LEVELS b, LPVOID c)
{
    return !wl_busy() && crt_caller(WL_CALLER) ? hGetFileAttributesExW(a, b, c) : oKbGetFileAttributesExW(a, b, c);
}

static BOOL(WINAPI *oKbSetFileAttributesW)(LPCWSTR a, DWORD b);
static BOOL WINAPI hKbSetFileAttributesW(LPCWSTR a, DWORD b)
{
    return !wl_busy() && crt_caller(WL_CALLER) ? hSetFileAttributesW(a, b) : oKbSetFileAttributesW(a, b);
}

static HANDLE(WINAPI *oKbFindFirstFileExW)(LPCWSTR a, FINDEX_INFO_LEVELS b, LPVOID c, FINDEX_SEARCH_OPS d, LPVOID e, DWORD f);
static HANDLE WINAPI hKbFindFirstFileExW(LPCWSTR a, FINDEX_INFO_LEVELS b, LPVOID c, FINDEX_SEARCH_OPS d, LPVOID e, DWORD f)
{
    return !wl_busy() && crt_caller(WL_CALLER) ? hFindFirstFileExW(a, b, c, d, e, f) : oKbFindFirstFileExW(a, b, c, d, e, f);
}

static BOOL(WINAPI *oKbFindNextFileW)(HANDLE a, LPWIN32_FIND_DATAW b);
static BOOL WINAPI hKbFindNextFileW(HANDLE a, LPWIN32_FIND_DATAW b)
{
    return !wl_busy() && crt_caller(WL_CALLER) ? hFindNextFileW(a, b) : oKbFindNextFileW(a, b);
}

static BOOL(WINAPI *oKbFindClose)(HANDLE a);
static BOOL WINAPI hKbFindClose(HANDLE a)
{
    return !wl_busy() && crt_caller(WL_CALLER) ? hFindClose(a) : oKbFindClose(a);
}

static BOOL(WINAPI *oKbReadFile)(HANDLE a, LPVOID b, DWORD c, LPDWORD d, LPOVERLAPPED e);
static BOOL WINAPI hKbReadFile(HANDLE a, LPVOID b, DWORD c, LPDWORD d, LPOVERLAPPED e)
{
    return !wl_busy() && crt_caller(WL_CALLER) ? hReadFile(a, b, c, d, e) : oKbReadFile(a, b, c, d, e);
}

static BOOL(WINAPI *oKbWriteFile)(HANDLE a, LPCVOID b, DWORD c, LPDWORD d, LPOVERLAPPED e);
static BOOL WINAPI hKbWriteFile(HANDLE a, LPCVOID b, DWORD c, LPDWORD d, LPOVERLAPPED e)
{
    return !wl_busy() && crt_caller(WL_CALLER) ? hWriteFile(a, b, c, d, e) : oKbWriteFile(a, b, c, d, e);
}

static BOOL(WINAPI *oKbCloseHandle)(HANDLE a);
static BOOL WINAPI hKbCloseHandle(HANDLE a)
{
    return !wl_busy() && crt_caller(WL_CALLER) ? hCloseHandle(a) : oKbCloseHandle(a);
}

static WlHook g_hooks[] = {
    WL_HOOK(L"kernel32.dll", DeleteFileA),
    WL_HOOK(L"kernel32.dll", DeleteFileW),
    WL_HOOK(L"kernel32.dll", RemoveDirectoryA),
    WL_HOOK(L"kernel32.dll", RemoveDirectoryW),
    WL_HOOK(L"kernel32.dll", GetFileAttributesExA),
    WL_HOOK(L"kernel32.dll", GetFileAttributesExW),
    WL_HOOK(L"kernel32.dll", SetFileAttributesA),
    WL_HOOK(L"kernel32.dll", SetFileAttributesW),
    WL_HOOK(L"kernel32.dll", CopyFileA),
    WL_HOOK(L"kernel32.dll", CopyFileW),
    WL_HOOK(L"kernel32.dll", MoveFileA),
    WL_HOOK(L"kernel32.dll", MoveFileW),
    WL_HOOK(L"kernel32.dll", MoveFileExA),
    WL_HOOK(L"kernel32.dll", MoveFileExW),
    WL_HOOK(L"kernel32.dll", ReplaceFileA),
    WL_HOOK(L"kernel32.dll", ReplaceFileW),
    WL_HOOK(L"kernel32.dll", SetCurrentDirectoryA),
    WL_HOOK(L"kernel32.dll", CreateFileA),
    WL_HOOK(L"kernel32.dll", CreateFileW),
    {L"kernelbase.dll", "CreateFileW", (void *)hBaseCreateFileW, (void **)&oBaseCreateFileW, 0},
    {L"kernelbase.dll", "CreateFileA", (void *)hBaseCreateFileA, (void **)&oBaseCreateFileA, 0},
    {L"kernelbase.dll", "GetFileAttributesW", (void *)hBaseGetFileAttributesW, (void **)&oBaseGetFileAttributesW, 0},
    {L"kernelbase.dll", "SearchPathW", (void *)hBaseSearchPathW, (void **)&oBaseSearchPathW, 0},
    {L"kernelbase.dll", "DeleteFileW", (void *)hKbDeleteFileW, (void **)&oKbDeleteFileW, 0},
    {L"kernelbase.dll", "MoveFileExW", (void *)hKbMoveFileExW, (void **)&oKbMoveFileExW, 0},
    {L"kernelbase.dll", "CreateDirectoryW", (void *)hKbCreateDirectoryW, (void **)&oKbCreateDirectoryW, 0},
    {L"kernelbase.dll", "RemoveDirectoryW", (void *)hKbRemoveDirectoryW, (void **)&oKbRemoveDirectoryW, 0},
    {L"kernelbase.dll", "GetFileAttributesExW", (void *)hKbGetFileAttributesExW, (void **)&oKbGetFileAttributesExW, 0},
    {L"kernelbase.dll", "SetFileAttributesW", (void *)hKbSetFileAttributesW, (void **)&oKbSetFileAttributesW, 0},
    {L"kernelbase.dll", "FindFirstFileExW", (void *)hKbFindFirstFileExW, (void **)&oKbFindFirstFileExW, 0},
    {L"kernelbase.dll", "FindNextFileW", (void *)hKbFindNextFileW, (void **)&oKbFindNextFileW, 0},
    {L"kernelbase.dll", "FindClose", (void *)hKbFindClose, (void **)&oKbFindClose, 0},
    {L"kernelbase.dll", "ReadFile", (void *)hKbReadFile, (void **)&oKbReadFile, 0},
    {L"kernelbase.dll", "WriteFile", (void *)hKbWriteFile, (void **)&oKbWriteFile, 0},
    {L"kernelbase.dll", "CloseHandle", (void *)hKbCloseHandle, (void **)&oKbCloseHandle, 0},
    WL_HOOK(L"kernel32.dll", ReadFile),
    WL_HOOK(L"kernel32.dll", WriteFile),
    WL_HOOK(L"kernel32.dll", CloseHandle),
    WL_HOOK(L"kernel32.dll", GetFileAttributesA),
    WL_HOOK(L"kernel32.dll", GetFileAttributesW),
    WL_HOOK(L"kernel32.dll", FindFirstFileA),
    WL_HOOK(L"kernel32.dll", FindFirstFileW),
    WL_HOOK(L"kernel32.dll", FindFirstFileExA),
    WL_HOOK(L"kernel32.dll", FindFirstFileExW),
    WL_HOOK(L"kernel32.dll", FindNextFileA),
    WL_HOOK(L"kernel32.dll", FindNextFileW),
    WL_HOOK(L"kernel32.dll", FindClose),
    WL_HOOK(L"kernel32.dll", CreateDirectoryA),
    WL_HOOK(L"kernel32.dll", CreateDirectoryW),
    WL_HOOK(L"shell32.dll", SHCreateDirectoryExW),
    WL_HOOK(L"dbghelp.dll", MakeSureDirectoryPathExists),
    WL_HOOK(L"kernel32.dll", GetPrivateProfileStringA),
    WL_HOOK(L"kernel32.dll", GetPrivateProfileStringW),
    WL_HOOK(L"kernel32.dll", GetPrivateProfileIntA),
    WL_HOOK(L"kernel32.dll", GetPrivateProfileIntW),
    WL_HOOK(L"kernel32.dll", WritePrivateProfileStringA),
    WL_HOOK(L"kernel32.dll", WritePrivateProfileStringW),
};

void wl_files_hooks(void)
{
    wchar_t root[MAX_PATH], denied[8];
    if (GetEnvironmentVariableW(WL_ENV_WRITE_DIR, root, MAX_PATH) && root[0] && GetEnvironmentVariableW(WL_ENV_WRITE_DENIED, denied, 8) &&
        denied[0] == L'1')
    {
        wcscpy_s(g_writeRoot, MAX_PATH, root);
        wcscpy_s(g_writeFailed, MAX_PATH, root);
        g_writeDenied = 1; // the launcher's test: before the settings are read (wl_settings_init)
    }
    wl_hooks_add(g_hooks, sizeof g_hooks / sizeof g_hooks[0]);
}
