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

// windowsloader launcher: starts a Windows arcade game suspended, injects windowsloader32.dll or
// windowsloader64.dll into it (LoadLibraryW through CreateRemoteThread), resumes it and waits.
// The game stays in its own folder and runs from there: some games (Raw Thrills) need fixed paths.

#include <windows.h>
#include <tlhelp32.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

#include "debugstart.h"
#include "gamelist.h"
#include "picker.h"
#include "filecrc.h"
#include "lang.h"
#include "wlshared.h"
#include "writedir.h"

#ifdef _WIN64
#define WL_SELF_BITS   64
#define WL_SELF_DLL    L"windowsloader64.dll"
#define WL_SIBLING_EXE L"windowsloader.exe"
#else
#define WL_SELF_BITS   32
#define WL_SELF_DLL    L"windowsloader32.dll"
#define WL_SIBLING_EXE L"windowsloader64.exe"
#endif

#define CMDLINE_MAX 32768

// ------------------------------------------------------------------------------
// Console output (UTF-8, also works when stdout is a pipe)
// ------------------------------------------------------------------------------

static int g_quiet;
static HANDLE g_msgOut; // the launcher's messages and the game's log: stdout, or stderr in agent mode (stdout is the protocol's)

static void out_raw(const char *s, DWORD len)
{
    DWORD written;
    if (!g_msgOut)
        g_msgOut = GetStdHandle(STD_OUTPUT_HANDLE);
    WriteFile(g_msgOut, s, len, &written, NULL);
}

static void say(const char *fmt, ...)
{
    char buf[4096];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    if (n >= (int)sizeof buf)
        n = sizeof buf - 1;
    out_raw(buf, (DWORD)n);
}

// UTF-16 to UTF-8 for messages; a few rotating buffers so one say() can use several
static const char *u8(const wchar_t *w)
{
    static char bufs[4][MAX_PATH * 4];
    static int next;
    char *b = bufs[next++ & 3];
    wl_utf8(w, b, sizeof bufs[0]);
    return b;
}

static void say_error(const char *what)
{
    DWORD err = GetLastError();
    char msg[512] = "";
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, err, 0, msg, sizeof msg, NULL);
    size_t len = strlen(msg);
    while (len && (msg[len - 1] == '\n' || msg[len - 1] == '\r'))
        msg[--len] = 0;
    say("windowsloader: %s failed (error %lu: %s)\n", what, err, msg);
}

static void usage(void)
{
    say("windowsloader " WL_BUILD_VERSION " " WL_EDITION " - runs Windows arcade games with emulated cabinet hardware\n"
        "\n"
        "Usage: %s [options] <game.exe> [game arguments...]\n"
        "       %s alone opens the game picker (the games of the games folder, see README.md)\n"
        "The game may be given by its folder (the program of a game windowsloader knows there). A Konami AVS\n"
        "game is its DLL (Road Fighters 3D: jgt.dll), run in wl_avsboot.exe from this launcher's folder.\n"
        "\n"
        "Options:\n"
        "  --log <file>     log written by the game side (default: windowsloader.log beside this launcher, or at the\n"
        "                   write folder's root; none with [Launcher] LOG = false); the one before kept as\n"
        "                   <name>.old.log\n"
        "  --fullscreen     let the game switch the display to full screen (default: kept in a window)\n"
        "  --timeout <s>    stop the game after <s> seconds (for tests)\n"
        "  --iolimit <n>    max reads/writes logged per device handle (default: 500)\n"
        "  --quiet          do not echo the log on this console\n"
        "  --debug          start the game under the launcher as its debugger ([Launcher] DEBUG): the DLLs it loads,\n"
        "                   its errors and a crash, in <log>.debug.log, a minidump in <log>.crash.dmp\n"
        "  --agent          drive the game over stdin/stdout (linuxloader's agent protocol); messages go to stderr\n"
        "  --controllers, --agent-inputs  with --agent: the controllers are read and get the force feedback\n"
        "                   too (opens vJoy)\n"
        "  -c, --config <file>  settings file (default: windowsloader.ini next to this launcher, or the game's\n"
        "                   <short name>.ini beside it when there is one)\n"
        "  --set SECTION.KEY=VALUE  overrides one setting of the file, e.g. --set Display.ASPECT_RATIO=4:3_CROP\n"
        "                   (repeatable)\n"
        "  --write-dir <folder>  everything written goes there, the launcher's and the game's folders only\n"
        "                   read (default: [Paths] WRITE_DIR of the settings file, none when empty)\n"
        "  --seed-dir <folder>  with a write folder: <folder>\\<short name> holds the files WRITE_DIR\\<short name>\n"
        "                   starts with (settings, calibration, free play), each copied there when absent, a\n"
        "                   file already there never replaced; relative to the launcher's folder (default:\n"
        "                   [Paths] SEED_DIR of the settings file)\n"
        "  --list-games     the games windowsloader knows, one line per program: the game, its short name,\n"
        "                   its version, its force feedback and link between cabinets (yes, partly, no),\n"
        "                   the program, the program's CRC32 in the known copies (for\n"
        "                   information: a program with another CRC32 is played all the same, but for the\n"
        "                   games told by it: Raw Thrills' sdaemon.exe, Crazy Speed Arcade's Client_r.exe,\n"
        "                   Road Fighters 3D's jgt.dll)\n"
        "  --version        the version, in one line: windowsloader <version> <edition> (<32|64>-bit)\n"
        "  -h, --help       this help\n"
        "\n"
        "A 32-bit game needs windowsloader.exe + windowsloader32.dll, a 64-bit game windowsloader64.exe +\n"
        "windowsloader64.dll; each launcher hands the other kind of game to its sibling in the same folder.\n",
        WL_SELF_BITS == 64 ? "windowsloader64" : "windowsloader", WL_SELF_BITS == 64 ? "windowsloader64" : "windowsloader");
}

// --list-games: the games of the table (gamelist.cpp), one line per program it takes: the game, its
// short name (its settings' [Game.<name>], its WRITE_DIR\<name>), its version ("-" when the copies
// do not tell it), how far windowsloader plays its force feedback and its link between cabinets
// (yes, partly, no: GAMES.md), the program, its CRC-32 ("--------" when not known). The CRC-32 is that
// of the known copies, for information: a program with another one is recognized and played the same, but
// for the games told by it (Raw Thrills' sdaemon.exe, Crazy Speed Arcade, Road Fighters 3D)
static const char *feature_text(int feature)
{
    return feature == WL_FEATURE_YES ? "yes" : feature == WL_FEATURE_PARTLY ? "partly" : "no";
}

static void list_games(void)
{
    // The columns as wide as their longest text
    int wTitle = 4, wName = 4, wVersion = 7, wProgram = 7;
    for (int i = 0; i < g_wlKnownGameCount; i++)
    {
        const WlKnownGame *g = &g_wlKnownGames[i];
        int n;
        if ((n = (int)strlen(g->title)) > wTitle)
            wTitle = n;
        if ((n = (int)strlen(g->name)) > wName)
            wName = n;
        if ((n = (int)strlen(g->version)) > wVersion)
            wVersion = n;
        for (int k = 0; k < 3 && g->exes[k]; k++)
            if ((n = (int)wcslen(g->exes[k])) > wProgram)
                wProgram = n;
    }
    say("%-*s  %-*s  %-*s  %-6s  %-6s  %-*s  %s\n", wTitle, "Game", wName, "Name", wVersion, "Version", "FFB", "Link", wProgram, "Program",
        "CRC32");
    for (int i = 0; i < g_wlKnownGameCount; i++)
    {
        const WlKnownGame *g = &g_wlKnownGames[i];
        // a row per program, or per known copy when one program has several (crc32[] past exes[])
        for (int k = 0; k < 3 && (g->exes[k] || g->crc32[k]); k++)
        {
            char crc[16] = "--------";
            if (g->crc32[k])
                snprintf(crc, sizeof crc, "%08lX", (unsigned long)g->crc32[k]);
            const wchar_t *exe = g->exes[k] ? g->exes[k] : g->exes[0];
            say("%-*s  %-*s  %-*s  %-6s  %-6s  %-*s  %s\n", wTitle, g->title, wName, g->name, wVersion, g->version[0] ? g->version : "-",
                feature_text(g->ffb), feature_text(g->link), wProgram, u8(exe), crc);
        }
    }
}

// ------------------------------------------------------------------------------
// Helpers
// ------------------------------------------------------------------------------

// 32 or 64 for an x86 / x64 PE file, 0 for anything else, -1 when it cannot be read
static int pe_bits(const wchar_t *path)
{
    WlPeHeader pe;
    int read = wl_pe_header(path, &pe);
    if (read <= 0)
        return read;
    return pe.machine == IMAGE_FILE_MACHINE_I386 ? 32 : pe.machine == IMAGE_FILE_MACHINE_AMD64 ? 64 : 0;
}

// A DLL (IMAGE_FILE_DLL): the game of a Konami AVS cabinet, run in wl_avsboot.exe (src/avsboot)
static int pe_dll(const wchar_t *path)
{
    WlPeHeader pe;
    return wl_pe_header(path, &pe) > 0 && (pe.characteristics & IMAGE_FILE_DLL);
}

// A folder given as the game: the program of a game of the table there (gamelist.cpp), in path
// (MAX_PATH). 0 when the folder has none
static int game_in_folder(wchar_t *path)
{
    for (int i = 0; i < g_wlKnownGameCount; i++)
        for (int k = 0; k < 3 && g_wlKnownGames[i].exes[k]; k++)
        {
            wchar_t program[MAX_PATH];
            swprintf(program, MAX_PATH, L"%s\\%s", path, g_wlKnownGames[i].exes[k]);
            if (GetFileAttributesW(program) != INVALID_FILE_ATTRIBUTES && wl_known_game(program, NULL))
            {
                wcscpy_s(path, MAX_PATH, program);
                return 1;
            }
        }
    return 0;
}

// A console program (the PE's subsystem 3, IMAGE_SUBSYSTEM_WINDOWS_CUI): Storm Racer G's racing.exe
static int pe_console(const wchar_t *path)
{
    WlPeHeader pe;
    return wl_pe_header(path, &pe) > 0 && pe.subsystem == IMAGE_SUBSYSTEM_WINDOWS_CUI;
}

// Mario Kart DX 1.05 needs more than 2 GB here, without saying so in its program's header: with less
// than 25 MB in one piece left, its title's textures never load, and the title never reads the item
// button. Winter X Games SnoCross (2022, its sdaemon.exe told by its CRC-32) the same: its textures
// fail (D3DERR_OUTOFVIDEOMEMORY) as its race loads, then it crashes (+0xd4c99). A process's limit
// comes from its program's header, when it is made (writedir.h). The name of its folder in the
// write folder; NULL when the program does not need it
static const wchar_t *needs_large_address(const wchar_t *path)
{
    const wchar_t *base = wcsrchr(path, L'\\');
    if (!_wcsicmp(base ? base + 1 : path, L"sdaemon.exe"))
        return wl_file_crc32(path) == 0x873E033B ? L"snocross" : NULL;
    if (_wcsicmp(base ? base + 1 : path, L"MK_AGP3_FINAL.exe"))
        return NULL;
    WlPeHeader pe;
    int needs = wl_pe_header(path, &pe) > 0 && pe.timeDateStamp == 0x582179A8 && !(pe.characteristics & IMAGE_FILE_LARGE_ADDRESS_AWARE);
    return needs ? L"mkdx" : NULL;
}

// The log of the run before kept: x.log renamed x.old.log (the one before it gone), the new one
// made by the game's side
static void keep_previous_log(const wchar_t *path)
{
    if (!path[0] || GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES)
        return;
    wchar_t old[MAX_PATH];
    wcsncpy_s(old, MAX_PATH, path, _TRUNCATE);
    size_t n = wcslen(old);
    if (n >= 4 && !_wcsicmp(old + n - 4, L".log"))
        old[n - 4] = 0;
    wcscat_s(old, MAX_PATH, L".old.log");
    MoveFileExW(path, old, MOVEFILE_REPLACE_EXISTING);
}

// Strips the file name: "C:\a\b.exe" -> "C:\a"
static void parent_dir(wchar_t *path)
{
    wchar_t *slash = wcsrchr(path, L'\\');
    if (slash)
        *slash = 0;
}

static void append_chars(wchar_t *cmd, size_t cap, wchar_t c, size_t count)
{
    size_t len = wcslen(cmd);
    while (count-- && len + 1 < cap)
        cmd[len++] = c;
    cmd[len] = 0;
}

// Appends one argument, quoted so that CommandLineToArgvW and the CRT read it back unchanged
static void append_arg(wchar_t *cmd, size_t cap, const wchar_t *arg)
{
    if (cmd[0])
        append_chars(cmd, cap, L' ', 1);
    if (arg[0] && !wcspbrk(arg, L" \t\n\v\""))
    {
        wcscat_s(cmd, cap, arg);
        return;
    }
    append_chars(cmd, cap, L'"', 1);
    for (const wchar_t *p = arg;; p++)
    {
        size_t backslashes = 0;
        while (*p == L'\\')
        {
            p++;
            backslashes++;
        }
        if (*p == 0)
        {
            append_chars(cmd, cap, L'\\', backslashes * 2);
            break;
        }
        if (*p == L'"')
        {
            append_chars(cmd, cap, L'\\', backslashes * 2 + 1);
            append_chars(cmd, cap, L'"', 1);
        }
        else
        {
            append_chars(cmd, cap, L'\\', backslashes);
            append_chars(cmd, cap, *p, 1);
        }
    }
    append_chars(cmd, cap, L'"', 1);
}

// The raw command line without the program name, to forward it untouched
static const wchar_t *skip_argv0(const wchar_t *cl)
{
    if (*cl == L'"')
    {
        cl++;
        while (*cl && *cl != L'"')
            cl++;
        if (*cl)
            cl++;
    }
    else
    {
        while (*cl && *cl != L' ' && *cl != L'\t')
            cl++;
    }
    while (*cl == L' ' || *cl == L'\t')
        cl++;
    return cl;
}

static int wait_child(HANDLE process)
{
    DWORD code = 1;
    WaitForSingleObject(process, INFINITE);
    GetExitCodeProcess(process, &code);
    return (int)code;
}

// A job whose processes end with the launcher, however it ends (Ctrl+C, agent stop, killed). A
// child started with CREATE_BREAKAWAY_FROM_JOB may leave it (BREAKAWAY_OK): the hook's helper
// that starts the game again after it quits for its test mode (Initial D 8)
static HANDLE kill_job(void)
{
    HANDLE job = CreateJobObjectW(NULL, NULL);
    if (!job)
        return NULL;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {0};
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_BREAKAWAY_OK;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li))
    {
        CloseHandle(job);
        return NULL;
    }
    return job;
}

// Windows 7 refuses a second job to a process that has one: a game started through the sibling is then in
// the first launcher's, and ends with it all the same
static int in_kill_job(void)
{
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {0};
    return QueryInformationJobObject(NULL, JobObjectExtendedLimitInformation, &li, sizeof li, NULL) &&
           (li.BasicLimitInformation.LimitFlags & JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE);
}

// Hands a game of the other bitness to the sibling launcher, with the same arguments
static int run_sibling(const wchar_t *selfDir, int gameBits)
{
    wchar_t exe[MAX_PATH];
    swprintf(exe, MAX_PATH, L"%s\\%s", selfDir, WL_SIBLING_EXE);
    if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES)
    {
        say("windowsloader: this is a %d-bit game and %s is missing next to this launcher.\n", gameBits, u8(WL_SIBLING_EXE));
        return 1;
    }

    static wchar_t cmd[CMDLINE_MAX];
    swprintf(cmd, CMDLINE_MAX, L"\"%s\" %s", exe, skip_argv0(GetCommandLineW()));

    STARTUPINFOW si = {sizeof si};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe, cmd, NULL, NULL, TRUE, CREATE_SUSPENDED, NULL, NULL, &si, &pi))
    {
        say_error("starting the sibling launcher");
        return 1;
    }
    // A front end that ends this launcher ends the sibling too, and its game with it
    HANDLE job = kill_job();
    if (job)
        AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    int code = wait_child(pi.hProcess);
    CloseHandle(pi.hProcess);
    if (job)
        CloseHandle(job);
    return code;
}

// True when a module with this file name is loaded in the process
static int remote_has_module(DWORD pid, const wchar_t *dllPath)
{
    const wchar_t *name = wcsrchr(dllPath, L'\\');
    name = name ? name + 1 : dllPath;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE)
        return 0;
    int found = 0;
    MODULEENTRY32W me = {sizeof me};
    for (BOOL ok = Module32FirstW(snap, &me); ok && !found; ok = Module32NextW(snap, &me))
        found = _wcsicmp(me.szModule, name) == 0;
    CloseHandle(snap);
    return found;
}

// ------------------------------------------------------------------------------
// A port driver DLL the game imports statically (Ford Racing's INPOUT32.dll) would be loaded by
// Windows with the game's other imports, before windowsloader, and it reaches the hardware
// through a kernel driver. Before the suspended game initializes, its import is pointed at
// windowsloader's DLL (by its full path, as Detours does it), which exports the same functions
// at the same ordinals (wlhook.def). The same way, a Windows component's proxy left in the game's
// folder by another loader is replaced by Windows' own (is_system_component).
// ------------------------------------------------------------------------------

typedef LONG(NTAPI *NtQueryInformationProcessFn)(HANDLE, int, PVOID, ULONG, PULONG);

struct WlBasicInfo // PROCESS_BASIC_INFORMATION
{
    void *reserved1;
    void *peb;
    void *reserved2[2];
    ULONG_PTR pid;
    void *reserved3;
};

static int read_at(HANDLE p, ULONG_PTR addr, void *out, SIZE_T size)
{
    SIZE_T got = 0;
    return ReadProcessMemory(p, (LPCVOID)addr, out, size, &got) && got == size;
}

static int is_port_driver(const char *name)
{
    return !_stricmp(name, "inpout32.dll") || !_stricmp(name, "inpout32_d.dll") || !_stricmp(name, "inpoutx64.dll");
}

// A Windows component found in the game's folder is another loader's proxy (FFBArcadePlugin's
// dinput8.dll next to Wasteland Racers 2071, which opens the wheel itself): the game's import of it
// is pointed at Windows' own, by its full path
static int is_system_component(const char *name)
{
    static const char *names[] = {"dinput8.dll", "dinput.dll", "d3d8.dll", "d3d9.dll", "d3d11.dll", "dxgi.dll", "ddraw.dll",
                                  "opengl32.dll", "winmm.dll", "dsound.dll", "version.dll", "xinput1_3.dll", "xinput1_4.dll"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (!_stricmp(name, names[i]))
            return 1;
    return 0;
}

// Memory for the new name within 4 GB above the image, an RVA's reach
static ULONG_PTR alloc_after(HANDLE p, ULONG_PTR base, DWORD imageSize, SIZE_T size)
{
    for (ULONG_PTR at = (base + imageSize + 0xFFFF) & ~(ULONG_PTR)0xFFFF; at - base < 0x7FFF0000; at += 0x10000)
    {
        void *mem = VirtualAllocEx(p, (LPVOID)at, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (mem)
            return (ULONG_PTR)mem;
    }
    return 0;
}

static void redirect_imports(const PROCESS_INFORMATION *pi, const wchar_t *dll, const wchar_t *gameDir)
{
    NtQueryInformationProcessFn query = (NtQueryInformationProcessFn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess");
    WlBasicInfo bi;
    ULONG_PTR base = 0;
    if (!query || query(pi->hProcess, 0 /* ProcessBasicInformation */, &bi, sizeof bi, NULL) < 0 ||
        !read_at(pi->hProcess, (ULONG_PTR)bi.peb + 2 * sizeof(void *), &base, sizeof base)) // PEB.ImageBaseAddress
        return;
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS nt; // the launcher has the game's bitness
    if (!read_at(pi->hProcess, base, &dos, sizeof dos) || !read_at(pi->hProcess, base + dos.e_lfanew, &nt, sizeof nt))
        return;
    const IMAGE_DATA_DIRECTORY &dir = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (DWORD at = dir.VirtualAddress; dir.VirtualAddress && at + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= dir.VirtualAddress + dir.Size;
         at += sizeof(IMAGE_IMPORT_DESCRIPTOR))
    {
        IMAGE_IMPORT_DESCRIPTOR d;
        char name[64] = "";
        if (!read_at(pi->hProcess, base + at, &d, sizeof d) || !d.Name)
            break;
        read_at(pi->hProcess, base + d.Name, name, sizeof name - 1);
        // The replacement: windowsloader's DLL for a port driver, Windows' own for a component
        // whose proxy is in the game's folder
        wchar_t to[MAX_PATH], wname[64], local[MAX_PATH];
        MultiByteToWideChar(CP_ACP, 0, name, -1, wname, 64);
        swprintf(local, MAX_PATH, L"%s\\%s", gameDir, wname);
        if (is_port_driver(name))
            wcscpy_s(to, MAX_PATH, dll);
        else if (is_system_component(name) && GetFileAttributesW(local) != INVALID_FILE_ATTRIBUTES && GetSystemDirectoryW(to, MAX_PATH))
        {
            swprintf(to + wcslen(to), MAX_PATH - wcslen(to), L"\\%s", wname);
            if (GetFileAttributesW(to) == INVALID_FILE_ATTRIBUTES)
                continue;
        }
        else
            continue;
        char path[MAX_PATH * 2];
        int n = WideCharToMultiByte(CP_ACP, 0, to, -1, path, sizeof path, NULL, NULL);
        ULONG_PTR mem = n > 0 ? alloc_after(pi->hProcess, base, nt.OptionalHeader.SizeOfImage, (SIZE_T)n) : 0;
        DWORD old;
        if (!mem || !WriteProcessMemory(pi->hProcess, (LPVOID)mem, path, (SIZE_T)n, NULL) ||
            !VirtualProtectEx(pi->hProcess, (LPVOID)(base + at), sizeof d, PAGE_READWRITE, &old))
        {
            say("windowsloader: could not keep the game's %s out\n", name);
            continue;
        }
        d.Name = (DWORD)(mem - base);
        d.TimeDateStamp = 0; // not bound: resolved from the replacement's exports
        WriteProcessMemory(pi->hProcess, (LPVOID)(base + at), &d, sizeof d, NULL);
        VirtualProtectEx(pi->hProcess, (LPVOID)(base + at), sizeof d, old, &old);
        if (is_port_driver(name))
            say("  ports:  %s, imported by the game, replaced by windowsloader's own\n", name);
        else
            say("  import: %s of the game's folder (another loader's) left out, Windows' own loaded\n", name);
    }
}

// LoadLibraryW(dll) in the suspended game. The remote thread also runs the process
// initialization (static imports, TLS callbacks) before windowsloader's DLL, so the game's own imports
// are already loaded when DllMain installs the hooks.
static int inject(const PROCESS_INFORMATION *pi, const wchar_t *dll)
{
    size_t size = (wcslen(dll) + 1) * sizeof(wchar_t);
    void *remote = VirtualAllocEx(pi->hProcess, NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote)
    {
        say_error("VirtualAllocEx");
        return 0;
    }
    if (!WriteProcessMemory(pi->hProcess, remote, dll, size, NULL))
    {
        say_error("WriteProcessMemory");
        return 0;
    }

    LPTHREAD_START_ROUTINE loadLibrary = (LPTHREAD_START_ROUTINE)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
    HANDLE thread = CreateRemoteThread(pi->hProcess, NULL, 0, loadLibrary, remote, 0, NULL);
    if (!thread)
    {
        say_error("CreateRemoteThread");
        return 0;
    }

    HANDLE waits[2] = {thread, pi->hProcess};
    DWORD w = WaitForMultipleObjects(2, waits, FALSE, 60000);
    DWORD module = 0;
    GetExitCodeThread(thread, &module);
    CloseHandle(thread);

    if (w == WAIT_OBJECT_0 + 1)
    {
        DWORD code = 0;
        GetExitCodeProcess(pi->hProcess, &code);
        say("windowsloader: the game ended while starting (exit code 0x%08lX). 0xC0000135 means a missing DLL.\n", code);
        return 0;
    }
    if (w != WAIT_OBJECT_0)
    {
        say("windowsloader: the DLL did not load within 60 s.\n");
        return 0;
    }
    VirtualFreeEx(pi->hProcess, remote, 0, MEM_RELEASE);

    // The thread exit code is the low 32 bits of the module handle: 0 is an error,
    // except for a 64-bit base that happens to end in 32 zero bits.
    if (module == 0 && !remote_has_module(pi->dwProcessId, dll))
    {
        say("windowsloader: LoadLibraryW(%s) failed inside the game.\n", u8(dll));
        return 0;
    }
    return 1;
}

// A program the game needs beside it, started first under windowsloader too: an ALLS's
// amdaemon.exe, the platform's service, which the cabinet's script (App\Todoroki\StartApp.bat)
// starts from App\Todoroki 5 s before the game (Sega World Drivers Championship). Here a cabinet
// alone: amdaemon with the game's config.json and windowsloader's settings for a cabinet alone,
// which its module writes in the temporary folder ({temp}: alls.cpp); the game's -launch= from
// its option CABINET (g_gameOptionArgs). Initial D 6, 7 and 8's picodaemon.exe, the card
// reader-writer's daemon, which game.bat starts just before the game. Initial D Zero's two, in the
// table's order: amdaemon, then the shop's server box. The folders are the game's folder or one of
// its parents (up).
static const struct
{
    const wchar_t *game; // the game's file name
    int up;              // its folder's parents up to the companion's folder (its working folder)
    const wchar_t *exe;  // from there
    const wchar_t *args; // {temp}: the temporary folder
    DWORD waitMs;        // before the game starts
    int inExeDir;        // 1: its working folder is its own (exe's folder), not the one up from the game
    const wchar_t *name, *key; // when set: started only when the game's option [Game.<name>] <key> is not empty
} g_companions[] = {
    // Mario Kart Arcade GP DX: AMCUS\AMAuthd.exe, the cabinet's ALL.Net authentication daemon, which
    // TeknoParrot starts before the game and which the game reaches through COM (IAuth). Without it the
    // game finds no daemon (0x80040154, "ALL.Net library not started", daemon_state 0) and stays
    // offline whatever AUTH_SERVER says. Started only when the game is online (AUTH_SERVER), from its
    // own folder (its settings beside it); the game asks it again for 30 s (namco.cpp)
    {L"MK_AGP3_FINAL.exe", 0, L"AMCUS\\AMAuthd.exe", L"", 3000, 1, L"mkdx", L"AUTH_SERVER"},
    // Wangan Midnight Maximum Tune 6: the same AMAuthd (x64), beside wmn6r.exe, online only too
    {L"wmn6r.exe", 0, L"AMCUS\\AMAuthd.exe", L"", 3000, 1, L"wmmt6", L"AUTH_SERVER"},
    {L"Todoroki-Win64-Shipping.exe", 4, L"WindowsNoEditor\\AMDaemon\\amdaemon.exe",
     L"-c WindowsNoEditor\\AMDaemon\\config.json -c \"{temp}windowsloader-swdc-amdaemon.json\" -l WindowsNoEditor\\AMDaemon\\amdaemon.log",
     5000},
    // Initial D Arcade Stage Zero (Sega Nu): the export cabinet's settings, the first cabinet's
    // (the DIP switch alls.cpp gives), then windowsloader's for a cabinet alone
    {L"InitialD0_DX11_Nu.exe", 0, L"amdaemon.exe",
     L"-c configDHCP_Final_Common.json configDHCP_Final_EX.json configDHCP_Final_EX_ST1.json -c \"{temp}windowsloader-idz-amdaemon.json\"", 5000},
    // and the shop's server box, the cabinets' link to the game's online server (alls.cpp plays
    // that server on this PC)
    {L"InitialD0_DX11_Nu.exe", 0, L"ServerBoxD8_Nu_x64.exe", L"", 3000},
    // Initial D 6, 7 and 8's game.bat start it too: without it, Initial D 6 stops with error 5101 (417)
    // at "do you have a licence?"
    {L"id6_dump_.exe", 0, L"picodaemon.exe", L"", 1000},
    {L"InitialD6_GLW_RE_SBUU.exe", 0, L"picodaemon.exe", L"", 1000},
    {L"InitialD7_GLW_RE_SBYD_dumped_.exe", 0, L"picodaemon.exe", L"", 1000},
    {L"InitialD7_GLW_RE_SBYD.exe", 0, L"picodaemon.exe", L"", 1000},
    {L"InitialD8_GLW_RE_SBZZ_dumped_.exe", 0, L"picodaemon.exe", L"", 1000},
    {L"InitialD8_GLW_RE_SBZZ_redumped_.exe", 0, L"picodaemon.exe", L"", 1000},
    {L"InitialD8_GLW_RE_SBZZ_redumped4k_.exe", 0, L"picodaemon.exe", L"", 1000},
    // Initial D THE ARCADE (Sega ALLS, alls.cpp): DAC\AMDaemon\amdaemon.exe from its own folder, with
    // the copy's settings as its start.bat lists them (amdaemon keeps those whose conditions, the
    // region and the DIP switches alls.cpp gives, are met), then windowsloader's for a cabinet alone
    {L"GameProject-Win64-Shipping.exe", 4, L"AMDaemon\\amdaemon.exe",
     L"-c config_common.json config_ex.json config_jp.json config_laninstall_client_ex.json config_laninstall_client_jp.json "
     L"config_laninstall_server_ex.json config_laninstall_server_jp.json config_aime_high_ex.json config_aime_high_jp.json "
     L"config_aime_normal_ex.json config_aime_normal_jp.json config_seat_1_ex.json config_seat_1_jp.json config_seat_2_ex.json "
     L"config_seat_2_jp.json config_seat_3_ex.json config_seat_3_jp.json config_seat_4_ex.json config_seat_4_jp.json "
     L"config_seat_single_ex.json config_seat_single_jp.json config_hook.json -c \"{temp}windowsloader-idac-amdaemon.json\"",
     5000, 1},
};

// Folders a game's DLLs are in on its cabinet, found there through the PATH or the system folder:
// the same folders of the copy (from the game's folder) added to its PATH. Global VR's NASCAR race,
// C:\NASCAR\Game\NASCAR_GVR.exe: GvrIO.dll in C:\NASCAR\Shell\bin (the cabinet's PATH), gvrNetComm.dll
// and the 7.1 C runtime in C:\WINDOWS\system32 (the disc's layout, NASCAR\ and WINDOWS\ side by side)
static const struct
{
    const wchar_t *game; // the game's file name
    const wchar_t *dirs; // from the game's folder, ';' between them
} g_gameDllPaths[] = {
    {L"NASCAR_GVR.exe", L"..\\Shell\\bin;..\\..\\WINDOWS\\system32"},
    // Need for Speed Underground's race, C:\Underground\UndergroundGVR.exe: GVRInputRaw.dll,
    // PLUSDE.dll and the 7.1 C runtime in C:\WINDOWS\system32 (the discs' layout)
    {L"UndergroundGVR.exe", L"..\\WINDOWS\\system32"},
};

// Arguments a game always gets, unless its command line has them: Need for Speed Underground's
// race started alone, without the cabinet's database (its -nosql: PlusDE not initialized)
static const struct
{
    const wchar_t *game; // the game's file name
    const wchar_t *arg;
} g_gameFixedArgs[] = {
    {L"UndergroundGVR.exe", L"-nosql"},
};

static void game_fixed_args(const wchar_t *gamePath, wchar_t *cmd, int argc, wchar_t **argv, int first)
{
    const wchar_t *base = wcsrchr(gamePath, L'\\');
    base = base ? base + 1 : gamePath;
    for (int i = 0; i < (int)(sizeof g_gameFixedArgs / sizeof g_gameFixedArgs[0]); i++)
    {
        if (_wcsicmp(base, g_gameFixedArgs[i].game))
            continue;
        int given = 0;
        for (int a = first; a < argc; a++)
            given |= !_wcsicmp(argv[a], g_gameFixedArgs[i].arg);
        if (!given)
            append_arg(cmd, CMDLINE_MAX, g_gameFixedArgs[i].arg);
    }
}

// The RingWide games whose test mode is a program of its own, beside the game's: what the cabinet
// starts for its program 3, with its arguments. windowsloader's DLL asks for it at the game's end
// (WL_EXIT_TEST_MODE)
static const struct
{
    const wchar_t *game, *test, *arg;
} g_testPrograms[] = {
    {L"game.exe", L"gametest.exe", NULL}, // Sonic & Sega All-Stars Racing
    {L"M-DriveR_RingWide.exe", L"TestMode.exe", L"-t"},
    {L"M-DriveR_RingWide 1080P.exe", L"TestMode.exe", L"-t"},
    {L"M-DriveR_RingWide original.exe", L"TestMode.exe", L"-t"},
    {L"GameSampR_RingWide.exe", L"GameTestR_RingWide.exe", NULL}, // Let's Go Safari
};

// The test program of a game (its place in g_testPrograms, its path in test), -1: none;
// isTest: path is itself one of these test programs
static int test_program(const wchar_t *path, wchar_t *test, size_t cap, int *isTest)
{
    const wchar_t *base = wcsrchr(path, L'\\');
    base = base ? base + 1 : path;
    *isTest = 0;
    for (int i = 0; i < (int)(sizeof g_testPrograms / sizeof g_testPrograms[0]); i++)
    {
        if (!_wcsicmp(base, g_testPrograms[i].test))
            *isTest = 1;
        if (_wcsicmp(base, g_testPrograms[i].game))
            continue;
        return swprintf(test, cap, L"%.*s%s", (int)(base - path), path, g_testPrograms[i].test) < 0 ? -1 : i;
    }
    return -1;
}

// The arguments the cabinet gives the game (the game list's args: Dirty Drivin', Sega World Drivers
// Championship), in their order, before the options' and the fixed ones (the picker's games and the
// command line's alike); not those the command line has already, an option's value left out with it
// (-r 1360x768). Another version of the game (wl_known_game's otherVersion) gets them too, as in the
// picker
static void game_cabinet_args(const wchar_t *gamePath, wchar_t *cmd, int argc, wchar_t **argv, int first)
{
    int other = 0;
    const WlKnownGame *g = wl_known_game(gamePath, &other);
    if (!g || !g->args)
        return;
    int keep = -1; // the last option's choice, its value's too; -1 before the first option
    for (const wchar_t *p = g->args; *p;)
    {
        while (*p == L' ')
            p++;
        const wchar_t *end = wcschr(p, L' ');
        size_t len = end ? (size_t)(end - p) : wcslen(p);
        if (!len)
            break;
        wchar_t arg[256];
        swprintf(arg, 256, L"%.*s", (int)len, p);
        p += len;
        if (arg[0] == L'-' || keep < 0 || wcschr(arg, L'=')) // NAME=value is an option too, not the last one's value
        {
            const wchar_t *eq = wcschr(arg, L'=');
            size_t named = eq ? (size_t)(eq - arg) + 1 : wcslen(arg);
            int given = 0;
            for (int a = first; a < argc; a++)
                if (eq ? !_wcsnicmp(argv[a], arg, named) : !_wcsicmp(argv[a], arg))
                    given = 1;
            keep = !given;
        }
        if (keep && wcschr(arg, L'"'))
        {
            // Quoted by the list as the cabinet's own line is (-UserDir="..."): Unreal reads that line
            // as it is written, quotes escaped once more would be part of the folder's name
            wcscat_s(cmd, CMDLINE_MAX, L" ");
            wcscat_s(cmd, CMDLINE_MAX, arg);
        }
        else if (keep)
            append_arg(cmd, CMDLINE_MAX, arg);
    }
}

static void game_dll_path(const wchar_t *gamePath, const wchar_t *gameDir)
{
    const wchar_t *base = wcsrchr(gamePath, L'\\');
    base = base ? base + 1 : gamePath;
    for (int i = 0; i < (int)(sizeof g_gameDllPaths / sizeof g_gameDllPaths[0]); i++)
    {
        if (_wcsicmp(base, g_gameDllPaths[i].game))
            continue;
        static wchar_t path[32768];
        DWORD n = GetEnvironmentVariableW(L"PATH", path, 32768);
        if (n >= 32768)
            n = 0;
        path[n] = 0;
        for (const wchar_t *d = g_gameDllPaths[i].dirs; *d;)
        {
            const wchar_t *end = wcschr(d, L';');
            size_t len = end ? (size_t)(end - d) : wcslen(d);
            wchar_t rel[MAX_PATH], full[MAX_PATH];
            swprintf(rel, MAX_PATH, L"%s\\%.*s", gameDir, (int)len, d);
            DWORD fn = GetFullPathNameW(rel, MAX_PATH, full, NULL); // longer than full: not taken
            if (fn && fn < MAX_PATH && GetFileAttributesW(full) != INVALID_FILE_ATTRIBUTES &&
                wcslen(path) + wcslen(full) + 2 < 32768)
            {
                if (path[0])
                    wcscat_s(path, 32768, L";");
                wcscat_s(path, 32768, full);
                say("  PATH:   %s (the game's DLLs, as on its cabinet)\n", u8(full));
            }
            d += len + (end ? 1 : 0);
        }
        SetEnvironmentVariableW(L"PATH", path);
    }
}

// A game's option that gives it an argument, taken as the game starts: [Game.<short name>] KEY of
// the settings file (or of <short name>.ini beside windowsloader.ini, as the DLL reads it), or
// --set Game.KEY=VALUE or Game.<short name>.KEY=VALUE; the game's module declares it for the
// settings menu. Each value its argument, the first one the default; nothing added when the command
// line has an argument of that name already (-launch= for -launch=Cabinet)
static const struct
{
    const wchar_t *game;         // the game's file name
    const wchar_t *name, *key;   // its short name, the option
    const wchar_t *value, *arg;  // a value and its argument
} g_gameOptionArgs[] = {
    // Sega World Drivers Championship (alls.cpp): the full cabinet, its dashboard (the wheel's
    // buttons, the speed) and its LED board; or the mini cabinet, as TeknoParrot runs it
    {L"Todoroki-Win64-Shipping.exe", L"swdc", L"CABINET", L"CABINET", L"-launch=Cabinet"},
    {L"Todoroki-Win64-Shipping.exe", L"swdc", L"CABINET", L"MINI", L"-launch=MiniCabinet"},
    // Initial D THE ARCADE: the game's texts, Japanese or English (its start.bat's two lines)
    {L"GameProject-Win64-Shipping.exe", L"idac", L"CULTURE", L"JA", L"-culture=ja"},
    {L"GameProject-Win64-Shipping.exe", L"idac", L"CULTURE", L"EN", L"-culture=en"},
};

// The option's value: --set's last (Game.KEY or Game.<name>.KEY), else that of <name>.ini beside
// windowsloader.ini when there is one, else the settings file's, else def
static void game_option(const wchar_t *name, const wchar_t *key, const wchar_t *def, const wchar_t *iniPath, const wchar_t *sets,
                        wchar_t *out, size_t size)
{
    wcsncpy_s(out, size, def, _TRUNCATE);
    wchar_t file[MAX_PATH], section[64];
    wcsncpy_s(file, MAX_PATH, iniPath, _TRUNCATE);
    wchar_t *base = wcsrchr(file, L'\\');
    if (base && !_wcsicmp(base + 1, L"windowsloader.ini"))
    {
        swprintf(base + 1, MAX_PATH - (base + 1 - file), L"%s.ini", name);
        if (GetFileAttributesW(file) == INVALID_FILE_ATTRIBUTES)
            wcsncpy_s(file, MAX_PATH, iniPath, _TRUNCATE);
    }
    swprintf(section, 64, L"Game.%s", name);
    GetPrivateProfileStringW(section, key, def, out, (DWORD)size, file);
    for (const wchar_t *line = sets; line && *line;)
    {
        const wchar_t *end = wcschr(line, L'\n');
        size_t n = end ? (size_t)(end - line) : wcslen(line);
        size_t k = wcslen(key), m = wcslen(name);
        if (n > 5 && !_wcsnicmp(line, L"Game.", 5))
        {
            // Game.KEY, or Game.<short name>.KEY (the DLL's settings.cpp reads both)
            const wchar_t *p = line + 5;
            size_t rest = n - 5;
            if (rest > m + 1 && !_wcsnicmp(p, name, m) && p[m] == L'.')
            {
                p += m + 1;
                rest -= m + 1;
            }
            if (rest > k && !_wcsnicmp(p, key, k) && p[k] == L'=')
                swprintf(out, size, L"%.*s", (int)(rest - k - 1), p + k + 1);
        }
        line = end ? end + 1 : NULL;
    }
}

// The interface's language (lang.h): [Launcher] LANGUAGE of the settings file, else AUTO, or
// --set Launcher.LANGUAGE=; handed to the DLL
static void language_setting(const wchar_t *iniPath, const wchar_t *sets, wchar_t *out, size_t size)
{
    GetPrivateProfileStringW(L"Launcher", L"LANGUAGE", L"AUTO", out, (DWORD)size, iniPath);
    for (const wchar_t *line = sets; line && *line;)
    {
        const wchar_t *end = wcschr(line, L'\n');
        size_t n = end ? (size_t)(end - line) : wcslen(line);
        if (n >= 18 && !_wcsnicmp(line, L"Launcher.LANGUAGE=", 18))
            swprintf(out, size, L"%.*s", (int)(n - 18), line + 18);
        line = end ? end + 1 : NULL;
    }
}

// [Launcher] DEBUG (--set Launcher.DEBUG=... wins): the game started under the launcher's debugger
static int debug_setting(const wchar_t *iniPath, const wchar_t *sets)
{
    wchar_t v[16];
    GetPrivateProfileStringW(L"Launcher", L"DEBUG", L"false", v, 16, iniPath);
    for (const wchar_t *line = sets; line && *line;)
    {
        const wchar_t *end = wcschr(line, L'\n');
        size_t n = end ? (size_t)(end - line) : wcslen(line);
        if (n >= 15 && !_wcsnicmp(line, L"Launcher.DEBUG=", 15))
            swprintf(v, 16, L"%.*s", (int)(n - 15 < 15 ? n - 15 : 15), line + 15);
        line = end ? end + 1 : NULL;
    }
    return !_wcsicmp(v, L"true") || !_wcsicmp(v, L"1") || !_wcsicmp(v, L"yes") || !_wcsicmp(v, L"on");
}

// The debugger's lines on the console, as the log's (not with --quiet)
static void debug_out(const char *line)
{
    if (!g_quiet)
        out_raw(line, (DWORD)strlen(line));
}

// The arguments the game's options give it (g_gameOptionArgs), added to its command line
static void game_option_args(const wchar_t *gamePath, wchar_t *cmd, int argc, wchar_t **argv, int first, const wchar_t *iniPath,
                             const wchar_t *sets)
{
    const wchar_t *base = wcsrchr(gamePath, L'\\');
    base = base ? base + 1 : gamePath;
    for (int i = 0; i < (int)(sizeof g_gameOptionArgs / sizeof g_gameOptionArgs[0]); i++)
    {
        // an option's first line only: its value, then its argument among its lines
        if (_wcsicmp(base, g_gameOptionArgs[i].game) || (i && !_wcsicmp(g_gameOptionArgs[i - 1].game, base) &&
                                                         !_wcsicmp(g_gameOptionArgs[i - 1].key, g_gameOptionArgs[i].key)))
            continue;
        wchar_t value[64];
        game_option(g_gameOptionArgs[i].name, g_gameOptionArgs[i].key, g_gameOptionArgs[i].value, iniPath, sets, value, 64);
        const wchar_t *arg = g_gameOptionArgs[i].arg;
        for (int j = i; j < (int)(sizeof g_gameOptionArgs / sizeof g_gameOptionArgs[0]) && !_wcsicmp(g_gameOptionArgs[j].game, base) &&
                        !_wcsicmp(g_gameOptionArgs[j].key, g_gameOptionArgs[i].key);
             j++)
            if (!_wcsicmp(value, g_gameOptionArgs[j].value))
                arg = g_gameOptionArgs[j].arg;
        const wchar_t *eq = wcschr(arg, L'=');
        size_t named = eq ? (size_t)(eq - arg) + 1 : wcslen(arg);
        int given = 0;
        for (int a = first; a < argc; a++)
            given |= !_wcsnicmp(argv[a], arg, named);
        if (!given)
            append_arg(cmd, CMDLINE_MAX, arg);
    }
}

// A process running a program of that file name (path's last part, case ignored), from any folder:
// AMAuthd's mutex has the same name whichever copy runs (another game's, another copy of this one).
// Its id and, in where, its program's path when it can be read; 0 when none
static DWORD program_running(const wchar_t *path, wchar_t *where, DWORD size)
{
    DWORD found = 0;
    where[0] = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return 0;
    const wchar_t *name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    PROCESSENTRY32W pe = {sizeof pe};
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe))
    {
        if (_wcsicmp(pe.szExeFile, name))
            continue;
        found = pe.th32ProcessID;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, found);
        DWORD n = size;
        if (!h || !QueryFullProcessImageNameW(h, 0, where, &n))
            wcsncpy_s(where, size, pe.szExeFile, _TRUNCATE);
        if (h)
            CloseHandle(h);
    }
    CloseHandle(snap);
    return found;
}

// The game's next companion from the table's entry *next on, in the table's order (*next then
// past it); 0 when there are no more
#define COMPANIONS 2
static int companion_of(const wchar_t *gamePath, const wchar_t *gameDir, const wchar_t *iniPath, const wchar_t *sets, int *next,
                        wchar_t *exe, wchar_t *dir, wchar_t *cmd, DWORD *waitMs)
{
    const wchar_t *base = wcsrchr(gamePath, L'\\');
    base = base ? base + 1 : gamePath;
    for (int i = *next; i < (int)(sizeof g_companions / sizeof g_companions[0]); i++)
    {
        if (_wcsicmp(base, g_companions[i].game))
            continue;
        wcsncpy_s(dir, MAX_PATH, gameDir, _TRUNCATE);
        for (int k = 0; k < g_companions[i].up; k++)
            parent_dir(dir);
        swprintf(exe, MAX_PATH, L"%s\\%s", dir, g_companions[i].exe);
        if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES)
            continue;
        if (g_companions[i].key)
        {
            wchar_t value[256];
            game_option(g_companions[i].name, g_companions[i].key, L"", iniPath, sets, value, 256);
            const wchar_t *v = value;
            while (*v == L' ' || *v == L'\t')
                v++;
            if (!*v)
                continue;
            // Already running, started by something else (a cabinet's script): a second AMAuthd stops on
            // its "AMAuthd" mutex with a message box left open (multiple start forbidden), so none is
            // started. The game does not reach one started outside windowsloader (IAuth 0x80004002: the
            // game stays offline): said here, to close it
            wchar_t running[MAX_PATH];
            DWORD pid = program_running(exe, running, MAX_PATH);
            if (pid)
            {
                say("windowsloader: %s already runs (process %lu, %s), started outside windowsloader: not started again. The "
                    "game does not reach it and stays offline: close it (or take it out of what starts it) for the game to be "
                    "online\n",
                    u8(g_companions[i].exe), pid, u8(running));
                continue;
            }
        }
        if (g_companions[i].inExeDir) // its own folder as its working folder: its settings' paths are from there
        {
            wcsncpy_s(dir, MAX_PATH, exe, _TRUNCATE);
            parent_dir(dir);
        }
        *next = i + 1;
        cmd[0] = 0;
        append_arg(cmd, CMDLINE_MAX, exe);
        size_t n = wcslen(cmd);
        cmd[n++] = L' ';
        wchar_t temp[MAX_PATH] = L"";
        GetTempPathW(MAX_PATH, temp);
        for (const wchar_t *a = g_companions[i].args; *a && n + MAX_PATH < CMDLINE_MAX;)
        {
            // A settings file of the list (a bare word ending in .json) the copy does not have left out:
            // amdaemon stops at a file it cannot read (segatools' config_hook.json, not in a cabinet's
            // copy of Initial D THE ARCADE 1.70). Only for a companion started in its own folder, its files'
            // paths from there
            if (g_companions[i].inExeDir && (a == g_companions[i].args || a[-1] == L' '))
            {
                size_t w = wcscspn(a, L" ");
                if (w > 5 && w < MAX_PATH - 1 && *a != L'"' && *a != L'-' && !_wcsnicmp(a + w - 5, L".json", 5))
                {
                    wchar_t file[MAX_PATH * 2];
                    swprintf(file, MAX_PATH * 2, L"%s\\%.*s", dir, (int)w, a);
                    if (GetFileAttributesW(file) == INVALID_FILE_ATTRIBUTES)
                    {
                        say("  %s: %.*s not in the copy, left out of its settings\n", u8(g_companions[i].exe), (int)w, u8(a));
                        a += w;
                        while (*a == L' ')
                            a++;
                        continue;
                    }
                }
            }
            if (!wcsncmp(a, L"{temp}", 6))
            {
                wcscpy_s(cmd + n, CMDLINE_MAX - n, temp);
                n += wcslen(temp);
                a += 6;
            }
            else
                cmd[n++] = *a++;
        }
        cmd[n] = 0;
        // WINDOWSLOADER_COMPANION_ARGS: more of them, for tests (another amdaemon config)
        wchar_t more[1024];
        if (GetEnvironmentVariableW(L"WINDOWSLOADER_COMPANION_ARGS", more, 1024) && more[0])
        {
            n = wcslen(cmd);
            swprintf(cmd + n, CMDLINE_MAX - n, L" %s", more);
        }
        *waitMs = g_companions[i].waitMs;
        return 1;
    }
    return 0;
}

// Copies what the DLL appended to the log since the last call to the launcher's console
static void echo_log(HANDLE *log, const wchar_t *path)
{
    if (g_quiet)
        return;
    if (*log == INVALID_HANDLE_VALUE)
    {
        *log = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
        if (*log == INVALID_HANDLE_VALUE)
            return;
    }
    char buf[8192];
    DWORD rd;
    while (ReadFile(*log, buf, sizeof buf, &rd, NULL) && rd)
        out_raw(buf, rd);
}

// ------------------------------------------------------------------------------
// Agent mode: stdin goes to the DLL's pipe, its answers to stdout
// ------------------------------------------------------------------------------

static HANDLE connect_agent(HANDLE process)
{
    wchar_t name[64];
    swprintf(name, 64, WL_AGENT_PIPE, GetProcessId(process));
    ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < 15000 && WaitForSingleObject(process, 0) == WAIT_TIMEOUT)
    {
        HANDLE pipe = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (pipe != INVALID_HANDLE_VALUE)
            return pipe;
        WaitNamedPipeW(name, 200);
    }
    say("windowsloader: no agent pipe from the game.\n");
    return INVALID_HANDLE_VALUE;
}

static DWORD WINAPI stdin_to_agent(LPVOID param)
{
    HANDLE pipe = (HANDLE)param;
    char buf[4096];
    DWORD rd, written;
    while (ReadFile(GetStdHandle(STD_INPUT_HANDLE), buf, sizeof buf, &rd, NULL) && rd)
        if (!WriteFile(pipe, buf, rd, &written, NULL))
            break;
    return 0;
}

// Polled rather than read by a thread: both directions share one synchronous handle, and a
// blocking read would hold the writes back
static void agent_to_stdout(HANDLE pipe)
{
    DWORD avail = 0, rd, written;
    char buf[8192];
    while (PeekNamedPipe(pipe, NULL, 0, NULL, &avail, NULL) && avail)
    {
        if (!ReadFile(pipe, buf, avail < sizeof buf ? avail : sizeof buf, &rd, NULL) || !rd)
            break;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), buf, rd, &written, NULL);
    }
}

// ------------------------------------------------------------------------------
// Main
// ------------------------------------------------------------------------------

// The working copies of the games run with a write folder that cannot be written (the DLL's
// files.cpp: %TEMP%\windowsloader-nosave-<pid>, the files a game cannot run without): removed once
// their process is gone, at each start (a game that crashed or was stopped) and at the end
#define NOSAVE L"windowsloader-nosave-"

static void remove_tree(const wchar_t *dir)
{
    static wchar_t pattern[1024];
    swprintf(pattern, 1024, L"%s\\*", dir);
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileW(pattern, &d);
    if (h != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L".."))
                continue;
            wchar_t *p = (wchar_t *)malloc(1024 * sizeof(wchar_t));
            if (!p)
                break;
            swprintf(p, 1024, L"%s\\%s", dir, d.cFileName);
            if ((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                remove_tree(p);
            else
            {
                SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(p);
            }
            free(p);
        } while (FindNextFileW(h, &d));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}

static void clean_working_copies(int atEnd)
{
    wchar_t temp[MAX_PATH], pattern[MAX_PATH + 32], dir[MAX_PATH + 64];
    if (!GetTempPathW(MAX_PATH, temp))
        return;
    swprintf(pattern, MAX_PATH + 32, L"%s" NOSAVE L"*", temp);
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileW(pattern, &d);
    if (h == INVALID_HANDLE_VALUE)
        return;
    int removed = 0;
    do
    {
        if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            continue;
        DWORD pid = wcstoul(d.cFileName + wcslen(NOSAVE), NULL, 10);
        HANDLE p = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : NULL;
        int alive = p && WaitForSingleObject(p, 0) == WAIT_TIMEOUT;
        if (p)
            CloseHandle(p);
        if (alive && !(atEnd && pid == GetCurrentProcessId()))
            continue; // another game's, running (this run's own removed at its end)
        swprintf(dir, MAX_PATH + 64, L"\\\\?\\%s%s", temp, d.cFileName); // its paths may be long
        remove_tree(dir);
        removed++;
    } while (FindNextFileW(h, &d));
    FindClose(h);
    if (removed)
        say(atEnd ? "windowsloader: the game's working copies removed from the temporary folder (%d folder(s))\n"
                  : "windowsloader: %d folder(s) of working copies left by an earlier run removed from the temporary folder\n",
            removed);
}

int wmain(int argc, wchar_t **argv)
{
    // Without a game: the picker, which runs the chosen game through this program again
    if (argc == 1)
        return wl_picker_run();

    UINT oldCP = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);

    const wchar_t *logArg = L"windowsloader.log";
    int logGiven = 0;
    const wchar_t *writeArg = NULL;
    const wchar_t *seedArg = NULL;
    int windowed = 1;
    int timeoutSec = 0;
    int ioLimit = 500;
    int agent = 0;
    int controllers = 0;
    int debugArg = 0;
    const wchar_t *configArg = NULL;
    static wchar_t sets[8192]; // --set's, one per line
    size_t setsLen = 0;

    int i = 1;
    for (; i < argc && argv[i][0] == L'-'; i++)
    {
        const wchar_t *a = argv[i];
        int hasValue = i + 1 < argc;
        if (!wcscmp(a, L"-h") || !wcscmp(a, L"--help"))
        {
            usage();
            return 0;
        }
        else if (!wcscmp(a, L"--version"))
        {
            say("windowsloader " WL_BUILD_VERSION " " WL_EDITION " (%d-bit)\n", WL_SELF_BITS);
            return 0;
        }
        else if (!wcscmp(a, L"--list-games"))
        {
            list_games();
            return 0;
        }
        else if (!wcscmp(a, L"--log") && hasValue)
        {
            logArg = argv[++i];
            logGiven = 1;
        }
        else if (!wcscmp(a, L"--write-dir") && hasValue)
            writeArg = argv[++i];
        else if (!wcscmp(a, L"--seed-dir") && hasValue)
            seedArg = argv[++i];
        else if (!wcscmp(a, L"--fullscreen"))
            windowed = 0;
        else if (!wcscmp(a, L"--timeout") && hasValue)
            timeoutSec = _wtoi(argv[++i]);
        else if (!wcscmp(a, L"--iolimit") && hasValue)
            ioLimit = _wtoi(argv[++i]);
        else if (!wcscmp(a, L"--quiet"))
            g_quiet = 1;
        else if (!wcscmp(a, L"--debug"))
            debugArg = 1;
        else if (!wcscmp(a, L"--controllers") || !wcscmp(a, L"--agent-inputs")) // linuxloader's name
            controllers = 1;
        else if ((!wcscmp(a, L"-c") || !wcscmp(a, L"--config")) && hasValue)
            configArg = argv[++i];
        else if (!wcsncmp(a, L"--set=", 6) || (!wcscmp(a, L"--set") && hasValue))
        {
            const wchar_t *value = a[5] == L'=' ? a + 6 : argv[++i];
            size_t n = wcslen(value);
            if (!wcschr(value, L'=') || !wcschr(value, L'.') || wcschr(value, L'\n') || setsLen + n + 2 > sizeof sets / sizeof sets[0])
            {
                say("windowsloader: --set %s: expected SECTION.KEY=VALUE\n", u8(value));
                return 1;
            }
            swprintf(sets + setsLen, sizeof sets / sizeof sets[0] - setsLen, L"%s%s", setsLen ? L"\n" : L"", value);
            setsLen = wcslen(sets);
        }
        else if (!wcscmp(a, L"--agent"))
        {
            agent = 1;
            g_msgOut = GetStdHandle(STD_ERROR_HANDLE);
        }
        else
        {
            say("windowsloader: unknown option or missing value: %s\n\n", u8(a));
            usage();
            return 1;
        }
    }
    if (i >= argc)
    {
        usage();
        return 1;
    }

    wchar_t gamePath[MAX_PATH], gameDir[MAX_PATH], logPath[MAX_PATH], selfDir[MAX_PATH], dllPath[MAX_PATH];
    DWORD gameLen = GetFullPathNameW(argv[i], MAX_PATH, gamePath, NULL), logLen = GetFullPathNameW(logArg, MAX_PATH, logPath, NULL);
    if (!gameLen || gameLen >= MAX_PATH || !logLen || logLen >= MAX_PATH) // longer than MAX_PATH too: not copied
    {
        if (gameLen >= MAX_PATH || logLen >= MAX_PATH)
            SetLastError(ERROR_FILENAME_EXCED_RANGE);
        say_error("GetFullPathName");
        return 1;
    }
    wcscpy_s(gameDir, MAX_PATH, gamePath);
    parent_dir(gameDir);
    GetModuleFileNameW(NULL, selfDir, MAX_PATH);
    parent_dir(selfDir);
    // The log beside this launcher, made anew at each start (the folder it is started from may be
    // any)
    if (!logGiven)
        swprintf(logPath, MAX_PATH, L"%s\\windowsloader.log", selfDir);

    // A folder's last backslash (PowerShell's completion gives one) would count as a level of its own
    // for the companions, sought some folders above the game
    for (size_t n = wcslen(gamePath); n > 3 && gamePath[n - 1] == L'\\'; n--)
        gamePath[n - 1] = 0;

    // A folder: the program of a game windowsloader knows there
    DWORD gameAttributes = GetFileAttributesW(gamePath);
    if (gameAttributes != INVALID_FILE_ATTRIBUTES && (gameAttributes & FILE_ATTRIBUTE_DIRECTORY))
    {
        wchar_t folder[MAX_PATH];
        wcscpy_s(folder, MAX_PATH, gamePath);
        if (!game_in_folder(gamePath))
        {
            say("windowsloader: %s holds no program of a game windowsloader knows (see --list-games).\n", u8(folder));
            return 1;
        }
        wcscpy_s(gameDir, MAX_PATH, gamePath);
        parent_dir(gameDir);
    }

    int bits = pe_bits(gamePath);
    if (bits < 0)
    {
        say("windowsloader: cannot open %s\n", u8(gamePath));
        return 1;
    }
    if (bits == 0)
    {
        say("windowsloader: %s is not an x86 or x64 Windows program.\n", u8(gamePath));
        return 1;
    }
    if (bits != WL_SELF_BITS)
        return run_sibling(selfDir, bits);

    // A Konami AVS game's DLL: started in wl_avsboot.exe, its program (src/avsboot), beside this
    // launcher; shown to the game as <the DLL's folder>\wl_avsboot.exe (WL_ENV_GAME_EXE)
    wchar_t avsHost[MAX_PATH] = L"";
    if (pe_dll(gamePath))
    {
        swprintf(avsHost, MAX_PATH, L"%s\\wl_avsboot.exe", selfDir);
        if (WL_SELF_BITS != 32 || GetFileAttributesW(avsHost) == INVALID_FILE_ATTRIBUTES)
        {
            say("windowsloader: %s is a game's DLL, and wl_avsboot.exe (32-bit), its program, is missing next to this launcher.\n",
                u8(gamePath));
            return 1;
        }
    }

    swprintf(dllPath, MAX_PATH, L"%s\\%s", selfDir, WL_SELF_DLL);
    if (GetFileAttributesW(dllPath) == INVALID_FILE_ATTRIBUTES)
    {
        say("windowsloader: %s is missing next to this launcher.\n", u8(dllPath));
        return 1;
    }

    // Settings for the DLL, inherited by the game
    wchar_t num[16];
    wchar_t controlsPath[MAX_PATH];
    swprintf(controlsPath, MAX_PATH, L"%s\\controls.ini", selfDir);
    wchar_t iniPath[MAX_PATH];
    swprintf(iniPath, MAX_PATH, L"%s\\windowsloader.ini", selfDir);
    DWORD iniLen = configArg ? GetFullPathNameW(configArg, MAX_PATH, iniPath, NULL) : 1;
    if (!iniLen || iniLen >= MAX_PATH) // longer than MAX_PATH too: not copied
    {
        if (iniLen >= MAX_PATH)
            SetLastError(ERROR_FILENAME_EXCED_RANGE);
        say_error("GetFullPathName");
        return 1;
    }
    // The write folder (--write-dir, else [Paths] WRITE_DIR, writedir.h): the settings files and the
    // log at its root, the game's writes in WRITE_DIR\<game> (the DLL's)
    wchar_t writeDir[MAX_PATH] = L"";
    int write = wl_write_dir_root(selfDir, writeArg, iniPath, writeDir, MAX_PATH);
    // The seed folder (--seed-dir, else [Paths] SEED_DIR of the same settings file as WRITE_DIR's,
    // writedir.h): only with a write folder that can be used; the DLL copies from it
    wchar_t seedDir[MAX_PATH] = L"";
    int seed = wl_seed_dir_root(selfDir, seedArg, iniPath, seedDir, MAX_PATH);
    // A file of the launcher's folder changed after its copy was made (a hand edit):
    // the copy is still the one read; said here, in the game's log and in its menu (the DLL's)
    static wchar_t older[4 * MAX_PATH + 8];
    older[0] = 0;
    if (write > 0)
    {
        wchar_t *paths[2] = {iniPath, controlsPath};
        const wchar_t *names[2] = {L"windowsloader.ini", L"controls.ini"};
        wchar_t first[2][MAX_PATH];
        for (int f = 0; f < 2 && write > 0; f++)
        {
            wcscpy_s(first[f], MAX_PATH, paths[f]);
            int r = wl_write_dir_file(writeDir, names[f], paths[f], MAX_PATH);
            if (r < 0)
            {
                // Not copied there: the folder is not used, the files read in their first place
                write = -3;
                for (int g = 0; g < f; g++)
                    wcscpy_s(paths[g], MAX_PATH, first[g]);
                older[0] = 0;
            }
            if (r <= 0)
                continue;
            say("windowsloader: %s, the one read, is older than %s: the changes made there since are not read (copy that file "
                "over it, or change the one in the write folder)\n", u8(paths[f]), u8(first[f]));
            size_t n = wcslen(older);
            swprintf(older + n, sizeof older / sizeof older[0] - n, L"%s|%s\n", paths[f], first[f]);
        }
        if (write > 0 && !logGiven)
            swprintf(logPath, MAX_PATH, L"%s\\windowsloader.log", writeDir);
    }
    // Not usable: nothing written anywhere, the usual places only read (writedir.h); no log but
    // --log's, the reason on this console and the debugger's output (the DLL's)
    if (write < 0)
    {
        say("windowsloader: the write folder %s is not used: %s (error %lu); nothing is saved: the settings and the game's saves "
            "are read in their usual places and not written, no log\n",
            u8(writeDir), write == -1 ? "it cannot be made" : write == -2 ? "a file cannot be written in it" : "a settings file cannot be copied there",
            wl_write_dir_error());
        if (!logGiven)
            logPath[0] = 0;
    }
    // [Launcher] LOG = false (the picker's and the game's menu's "Journal"): no log file
    int logOff = !logGiven && !wl_log_setting(iniPath);
    if (logOff)
        logPath[0] = 0;
    SetEnvironmentVariableW(WL_ENV_OLDER, older[0] ? older : NULL);
    if (seed && write <= 0)
        say("windowsloader: the seed folder %s is not used: %s\n", u8(seedDir),
            write ? "the write folder cannot be used, nothing is written" : "only with a write folder (--write-dir or [Paths] WRITE_DIR)");
    else if (seed < 0)
        say("windowsloader: the seed folder %s is not found: nothing is seeded\n", u8(seedDir));
    SetEnvironmentVariableW(WL_ENV_WRITE_DIR, write ? writeDir : NULL);
    SetEnvironmentVariableW(WL_ENV_SEED_DIR, seed > 0 && write > 0 ? seedDir : NULL);
    SetEnvironmentVariableW(WL_ENV_WRITE_DENIED, write < 0 ? L"1" : NULL);
    // Its essential files' working copies (the DLL's files.cpp): one folder for the game and its
    // companions, named after this launcher, removed at the end
    static wchar_t nosave[MAX_PATH];
    nosave[0] = 0;
    wchar_t tempDir[MAX_PATH];
    if (write < 0 && GetTempPathW(MAX_PATH, tempDir))
        swprintf(nosave, MAX_PATH, L"%s" NOSAVE L"%lu", tempDir, GetCurrentProcessId());
    SetEnvironmentVariableW(WL_ENV_NOSAVE, nosave[0] ? nosave : NULL);
    keep_previous_log(logPath);
    SetEnvironmentVariableW(WL_ENV_LOG, logPath);
    SetEnvironmentVariableW(WL_ENV_WINDOWED, windowed ? L"1" : L"0");
    swprintf(num, 16, L"%d", ioLimit);
    SetEnvironmentVariableW(WL_ENV_IOLIMIT, num);
    SetEnvironmentVariableW(WL_ENV_AGENT, agent ? L"1" : NULL);
    SetEnvironmentVariableW(WL_ENV_CONTROLLERS, controllers ? L"1" : NULL);
    SetEnvironmentVariableW(WL_ENV_CONTROLS, controlsPath);
    SetEnvironmentVariableW(WL_ENV_INI, iniPath);
    SetEnvironmentVariableW(WL_ENV_SET, setsLen ? sets : NULL);
    wchar_t language[16];
    language_setting(iniPath, setsLen ? sets : NULL, language, 16);
    SetEnvironmentVariableW(WL_ENV_LANGUAGE, language);
    // On a laptop with two graphics cards, an OpenGL game gets the dedicated NVIDIA one through the
    // Optimus shim's per-process switch (Direct3D games are given it by the DLL);
    // WINDOWSLOADER_GPU=default keeps Windows' choice
    wchar_t gpu[16] = L"";
    GetEnvironmentVariableW(L"WINDOWSLOADER_GPU", gpu, 16);
    if (_wcsicmp(gpu, L"default"))
        SetEnvironmentVariableW(L"SHIM_MCCOMPAT", L"0x800000001");
    // The known copy of Need for Speed Heat Takedown is patched for another loader (Unity Doorstop, a
    // winhttp.dll beside it): its patches take the controls away from the emulated boards. Its own
    // switch, read as it loads; another game may need its patches
    const WlKnownGame *known = wl_known_game(gamePath, NULL);
    if (known && !strcmp(known->name, "nfsheat"))
        SetEnvironmentVariableW(L"DOORSTOP_DISABLE", L"TRUE");

    static wchar_t cmd[CMDLINE_MAX];
    cmd[0] = 0;
    if (avsHost[0])
        append_arg(cmd, CMDLINE_MAX, avsHost);
    append_arg(cmd, CMDLINE_MAX, gamePath);
    for (int a = i + 1; a < argc; a++)
        append_arg(cmd, CMDLINE_MAX, argv[a]);
    game_cabinet_args(gamePath, cmd, argc, argv, i + 1);
    game_option_args(gamePath, cmd, argc, argv, i + 1, iniPath, setsLen ? sets : NULL);
    game_fixed_args(gamePath, cmd, argc, argv, i + 1);

    clean_working_copies(0);
    say("windowsloader " WL_BUILD_VERSION " " WL_EDITION " (%d-bit): %s\n", WL_SELF_BITS, u8(gamePath));
    say("  folder: %s\n  log:    %s\n  mode:   %s\n", u8(gameDir),
        logPath[0] ? u8(logPath) : logOff ? "none ([Launcher] LOG = false)" : "none (the write folder cannot be written)",
        windowed ? "windowed" : "full screen allowed");
    if (avsHost[0])
        say("  host:   %s (the game's program)\n", u8(avsHost));
    if (write > 0)
        say("  writes: %s\\<game> (the game's folder only read)\n", u8(writeDir));
    else if (write < 0)
        say("  writes: none, all refused (the game's folder only read)\n");
    int debugStart = debugArg || debug_setting(iniPath, setsLen ? sets : NULL);
    if (debugStart)
        say("  debug:  the game started under the launcher as its debugger (%s)\n", debugArg ? "--debug" : "[Launcher] DEBUG");

    HANDLE job = kill_job(); // the game and its children end with the launcher

    int reboots = 0;
handover: // a RingEdge game handing over to its test mode or back (WL_EXIT_TEST_MODE, _GAME_MODE), or the game started
          // again after it rebooted its cabinet (WL_EXIT_REBOOT): its companions too
    // The companions first (companion_of): their own logs, neither controllers nor agent (the game's)
    PROCESS_INFORMATION cpi[COMPANIONS] = {};
    wchar_t compExe[MAX_PATH], compDir[MAX_PATH], compLog[MAX_PATH];
    static wchar_t compCmd[CMDLINE_MAX];
    DWORD compWait = 0;
    for (int c = 0, next = 0; c < COMPANIONS && companion_of(gamePath, gameDir, iniPath, setsLen ? sets : NULL, &next, compExe, compDir, compCmd, &compWait); c++)
    {
        wcsncpy_s(compLog, MAX_PATH, logPath, _TRUNCATE); // game.log: game-companion.log, game-companion2.log
        wchar_t *dot = wcsrchr(compLog, L'.'), *slash = wcsrchr(compLog, L'\\');
        if (dot && (!slash || dot > slash))
            *dot = 0;
        if (logPath[0])
            wcscat_s(compLog, MAX_PATH, c ? L"-companion2.log" : L"-companion.log");
        else
            compLog[0] = 0; // no log
        keep_previous_log(compLog);
        SetEnvironmentVariableW(WL_ENV_LOG, compLog);
        SetEnvironmentVariableW(WL_ENV_AGENT, NULL);
        SetEnvironmentVariableW(WL_ENV_CONTROLS, NULL);
        SetEnvironmentVariableW(WL_ENV_COMPANION_OF, gamePath); // its game: the same write folder, no network outputs
        // Its console output to NUL, without a window: the launcher's is the agent's protocol in agent
        // mode (amdaemon prints its version). NUL is the only handle it inherits.
        SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
        HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
        SIZE_T attrSize = 0;
        InitializeProcThreadAttributeList(NULL, 1, 0, &attrSize);
        LPPROC_THREAD_ATTRIBUTE_LIST attrs = (LPPROC_THREAD_ATTRIBUTE_LIST)HeapAlloc(GetProcessHeap(), 0, attrSize);
        STARTUPINFOEXW csi = {{sizeof csi}};
        csi.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        csi.StartupInfo.hStdInput = csi.StartupInfo.hStdOutput = csi.StartupInfo.hStdError = nul;
        int listed = attrs && InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize) &&
                     UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &nul, sizeof nul, NULL, NULL);
        csi.lpAttributeList = listed ? attrs : NULL;
        BOOL created = nul != INVALID_HANDLE_VALUE && listed &&
                       CreateProcessW(compExe, compCmd, NULL, NULL, TRUE, CREATE_SUSPENDED | CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, NULL,
                                      compDir, &csi.StartupInfo, &cpi[c]);
        if (listed)
            DeleteProcThreadAttributeList(attrs);
        if (attrs)
            HeapFree(GetProcessHeap(), 0, attrs);
        if (nul != INVALID_HANDLE_VALUE)
            CloseHandle(nul);
        if (created)
        {
            if (job)
                AssignProcessToJobObject(job, cpi[c].hProcess);
            if (inject(&cpi[c], dllPath))
            {
                say("  with:   %s (pid %lu, log %s)\n", u8(compExe), cpi[c].dwProcessId, u8(compLog));
                ResumeThread(cpi[c].hThread);
                Sleep(compWait);
            }
            else
            {
                TerminateProcess(cpi[c].hProcess, 1);
                CloseHandle(cpi[c].hProcess);
                cpi[c].hProcess = NULL;
            }
            CloseHandle(cpi[c].hThread);
        }
        else
            say_error("CreateProcess (the companion)");
        SetEnvironmentVariableW(WL_ENV_LOG, logPath);
        SetEnvironmentVariableW(WL_ENV_AGENT, agent ? L"1" : NULL);
        SetEnvironmentVariableW(WL_ENV_CONTROLS, controlsPath);
        SetEnvironmentVariableW(WL_ENV_COMPANION_OF, NULL);
    }

    // The game's standard handles are NUL, the only handle it inherits: in agent mode the launcher's are
    // the agent's protocol, and a console game reading its input would wait for a key on a console
    // nobody sees (Storm Racer G then stands still before its first frame). A console game gets no
    // console window.
    SECURITY_ATTRIBUTES nulSa = {sizeof nulSa, NULL, TRUE};
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &nulSa, OPEN_EXISTING, 0, NULL);
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &attrSize);
    LPPROC_THREAD_ATTRIBUTE_LIST attrs = (LPPROC_THREAD_ATTRIBUTE_LIST)HeapAlloc(GetProcessHeap(), 0, attrSize);
    int listed = nul != INVALID_HANDLE_VALUE && attrs && InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize) &&
                 UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &nul, sizeof nul, NULL, NULL);
    STARTUPINFOEXW sie = {{sizeof sie}};
    DWORD flags = CREATE_SUSPENDED;
    if (listed)
    {
        sie.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        sie.StartupInfo.hStdInput = sie.StartupInfo.hStdOutput = sie.StartupInfo.hStdError = nul;
        sie.lpAttributeList = attrs;
        flags |= EXTENDED_STARTUPINFO_PRESENT;
    }
    if (pe_console(avsHost[0] ? avsHost : gamePath))
        flags |= CREATE_NO_WINDOW;
    // A copy of the program started from the write folder, or beside the launcher without one; in
    // the game's folder, and shown to it as its own (the DLL's WL_ENV_GAME_EXE). Nothing written when
    // the write folder cannot be written (nothing written elsewhere), the game then runs with its 2 GB
    static wchar_t startedPath[MAX_PATH];
    wcscpy_s(startedPath, MAX_PATH, gamePath);
    SetEnvironmentVariableW(WL_ENV_GAME_EXE, NULL);
    if (avsHost[0])
    {
        wcscpy_s(startedPath, MAX_PATH, avsHost);
        wchar_t shown[MAX_PATH];
        swprintf(shown, MAX_PATH, L"%s\\wl_avsboot.exe", gameDir);
        SetEnvironmentVariableW(WL_ENV_GAME_EXE, shown);
    }
    const wchar_t *largeName = needs_large_address(gamePath);
    if (largeName)
    {
        wchar_t copy[MAX_PATH];
        if (write < 0)
            say("windowsloader: this version needs a copy of its program with more than 2 GB, and the write folder cannot be written: "
                "started as it is, it may stop on a black screen after its attract\n");
        else if (wl_write_dir_large_address(write ? writeDir : selfDir, largeName, gamePath, copy, MAX_PATH))
        {
            wcscpy_s(startedPath, MAX_PATH, copy);
            SetEnvironmentVariableW(WL_ENV_GAME_EXE, gamePath);
            say("  copy:   %s (more than 2 GB; the game's file left as it is)\n", u8(copy));
        }
        else
            say("windowsloader: the copy of the program with more than 2 GB cannot be written (error %lu): started as it is, it may stop on "
                "a black screen after its attract\n", wl_write_dir_error());
    }
    game_dll_path(gamePath, gameDir);
    PROCESS_INFORMATION pi;
    BOOL started = debugStart ? wl_debug_start(startedPath, cmd, listed, flags, gameDir, &sie.StartupInfo, &pi, logPath, debug_out)
                              : CreateProcessW(startedPath, cmd, NULL, NULL, listed, flags, NULL, gameDir, &sie.StartupInfo, &pi);
    if (listed)
        DeleteProcThreadAttributeList(attrs);
    if (attrs)
        HeapFree(GetProcessHeap(), 0, attrs);
    if (nul != INVALID_HANDLE_VALUE)
        CloseHandle(nul);
    if (!started)
    {
        say_error("CreateProcess");
        for (int c = 0; c < COMPANIONS; c++)
            if (cpi[c].hProcess)
                TerminateProcess(cpi[c].hProcess, 1);
        return 1;
    }
    if (job && !AssignProcessToJobObject(job, pi.hProcess) && !in_kill_job())
        say_error("putting the game in a job object (it will survive the launcher)");

    redirect_imports(&pi, dllPath, gameDir);
    if (!inject(&pi, dllPath))
    {
        TerminateProcess(pi.hProcess, 1);
        if (debugStart)
            wl_debug_end();
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return 1;
    }

    say("  pid:    %lu\n", pi.dwProcessId);
    // The launcher's right to put a window in front (started by the program in front, or by the
    // picker that passed it on) passed on to the game, whose window comes seconds later (display.cpp)
    AllowSetForegroundWindow(pi.dwProcessId);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    HANDLE pipe = INVALID_HANDLE_VALUE;
    if (agent)
    {
        pipe = connect_agent(pi.hProcess);
        HANDLE t = pipe != INVALID_HANDLE_VALUE ? CreateThread(NULL, 0, stdin_to_agent, pipe, 0, NULL) : NULL;
        if (t)
            CloseHandle(t);
    }

    HANDLE log = INVALID_HANDLE_VALUE;
    ULONGLONG start = GetTickCount64();
    int stopped = 0;
    while (WaitForSingleObject(pi.hProcess, pipe != INVALID_HANDLE_VALUE ? 2 : 100) == WAIT_TIMEOUT)
    {
        if (pipe != INVALID_HANDLE_VALUE)
            agent_to_stdout(pipe);
        echo_log(&log, logPath);
        if (timeoutSec > 0 && GetTickCount64() - start >= (ULONGLONG)timeoutSec * 1000)
        {
            TerminateProcess(pi.hProcess, 0xDEAD);
            WaitForSingleObject(pi.hProcess, 5000);
            stopped = 1;
            break;
        }
    }
    if (pipe != INVALID_HANDLE_VALUE)
    {
        agent_to_stdout(pipe);
        CloseHandle(pipe);
    }
    echo_log(&log, logPath);
    if (log != INVALID_HANDLE_VALUE)
        CloseHandle(log);

    if (debugStart)
        wl_debug_end();
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    for (int c = COMPANIONS - 1; c >= 0; c--)
        if (cpi[c].hProcess) // the companions end with the game, as the cabinet's script ends them
        {
            TerminateProcess(cpi[c].hProcess, 0);
            WaitForSingleObject(cpi[c].hProcess, 5000);
            CloseHandle(cpi[c].hProcess);
            cpi[c].hProcess = NULL;
        }
    if (stopped)
    {
        say("windowsloader: game stopped after %d s (--timeout).\n", timeoutSec);
        code = 0; // the expected end of a timed test
    }
    else if ((code == WL_EXIT_TEST_MODE || code == WL_EXIT_GAME_MODE) && !agent && ++reboots <= 50)
    {
        // A game whose test mode is a program of its own: that one started, then the game again as it was
        // (the log of the one that ended kept as the previous one: the next writes its own)
        static wchar_t ownPath[MAX_PATH], ownCmd[CMDLINE_MAX];
        wchar_t test[MAX_PATH];
        int isTest, own = test_program(gamePath, test, MAX_PATH, &isTest);
        if (code == WL_EXIT_TEST_MODE && own >= 0)
        {
            if (GetFileAttributesW(test) == INVALID_FILE_ATTRIBUTES)
            {
                say("windowsloader: the game hands over to its test program, not found: %s\n", u8(test));
                code = 0;
                goto ended;
            }
            keep_previous_log(logPath);
            wcscpy_s(ownPath, MAX_PATH, gamePath);
            wcscpy_s(ownCmd, CMDLINE_MAX, cmd);
            wcscpy_s(gamePath, MAX_PATH, test);
            cmd[0] = 0;
            append_arg(cmd, CMDLINE_MAX, gamePath);
            if (g_testPrograms[own].arg)
                append_arg(cmd, CMDLINE_MAX, g_testPrograms[own].arg);
            say("windowsloader: the game hands over to its test program: %s\n", u8(gamePath));
            goto handover;
        }
        if (isTest)
        {
            if (!ownPath[0]) // the test program started by itself: nothing to go back to
            {
                say("windowsloader: the test program has ended.\n");
                code = 0;
                goto ended;
            }
            keep_previous_log(logPath);
            wcscpy_s(gamePath, MAX_PATH, ownPath);
            wcscpy_s(cmd, CMDLINE_MAX, ownCmd);
            ownPath[0] = 0;
            say("windowsloader: the test program hands over to the game: %s\n", u8(gamePath));
            goto handover;
        }
        // A RingEdge game handing over to its test mode (-t, the cabinet's gametest.bat) or back
        // to the game: the same program started again with or without -t
        size_t n = wcslen(cmd);
        int hasT = n >= 3 && !wcscmp(cmd + n - 3, L" -t");
        if (code == WL_EXIT_TEST_MODE && !hasT)
            append_arg(cmd, CMDLINE_MAX, L"-t");
        else if (code == WL_EXIT_GAME_MODE && hasT)
            cmd[n - 3] = 0;
        say("windowsloader: the game hands over to %s: started again%s.\n", code == WL_EXIT_TEST_MODE ? "its test mode" : "the game",
            code == WL_EXIT_TEST_MODE ? " with -t" : " without -t");
        keep_previous_log(logPath);
        goto handover;
    }
    else if (code == WL_EXIT_REBOOT)
    {
        // its settings changed (Raw Thrills: the link, its machine ID), taken at the cabinet's reboot
        if (!agent && ++reboots <= 3)
        {
            say("windowsloader: the game rebooted its cabinet to take its new settings: started again.\n");
            keep_previous_log(logPath);
            goto handover; // its companions with it, as at the cabinet's start
        }
        say("windowsloader: the game rebooted its cabinet to take its new settings: start it again.\n");
        code = 0;
    }
    else
        say("windowsloader: game exited with code %lu (0x%08lX).\n", code, code);

ended:
    clean_working_copies(1);
    if (job)
        CloseHandle(job);
    SetConsoleOutputCP(oldCP);
    return (int)code;
}
