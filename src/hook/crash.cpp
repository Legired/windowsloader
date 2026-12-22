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

// Logs the errors the game raises (access violations...) with the faulting module and offset,
// keeps windowsloader's CRT from killing the game on a bad argument, and logs where the game's threads
// stand when it stops presenting frames.

#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>

#include "agent.h"
#include "hooks.h"
#include "log.h"
#include "menu.h"

static volatile LONG g_reported;
static DWORD g_watchThread; // the freeze watch's: its faults are not the game's
static __declspec(thread) int t_walking; // walk_calls under way on this thread: its own faults (a broken frame chain) are caught there, not logged

static int walk_calls(CONTEXT c, void **calls, int max);
static void log_calls(const char *prefix, void **calls, int n);
static size_t readable_end(size_t p);
#define EXCEPTION_CALLS 16

static LONG CALLBACK on_exception(EXCEPTION_POINTERS *ep)
{
    DWORD code = ep->ExceptionRecord->ExceptionCode;
#ifndef _WIN64
    // C++ exceptions (the game's own, normal) are not errors: the first ones logged with their
    // message (MSVC's std::exception: its what() at +4) and the game's calls on the stack, an
    // uncaught one ending the game (abort, ExitProcess(3))
    static volatile LONG cppLogged;
    if (code == 0xE06D7363 && ep->ExceptionRecord->NumberParameters >= 3 && GetCurrentThreadId() != g_watchThread &&
        InterlockedIncrement(&cppLogged) <= 4)
    {
        const char *what = NULL;
        unsigned char *obj = (unsigned char *)ep->ExceptionRecord->ExceptionInformation[1];
        if (obj && !IsBadReadPtr(obj, 8))
        {
            const char *s = *(const char **)(obj + 4);
            if (s && !IsBadReadPtr(s, 1))
                what = s;
        }
        HMODULE exe = GetModuleHandleW(NULL);
        unsigned char *lo = (unsigned char *)exe;
        unsigned char *hi = lo + ((IMAGE_NT_HEADERS *)(lo + ((IMAGE_DOS_HEADER *)lo)->e_lfanew))->OptionalHeader.SizeOfImage;
        char calls[512];
        int len = 0;
        const DWORD *sp = (const DWORD *)ep->ContextRecord->Esp;
        size_t end = readable_end((size_t)sp); // past the stack's top, IsBadReadPtr's own fault comes back here
        for (int i = 0, n = 0; i < 256 && n < 16 && (size_t)(sp + i + 1) <= end; i++)
            if ((unsigned char *)sp[i] > lo + 0x1000 && (unsigned char *)sp[i] < hi)
            {
                len += snprintf(calls + len, sizeof calls - len, " +0x%lx", (unsigned long)((unsigned char *)sp[i] - lo));
                n++;
            }
        calls[len] = 0;
        wl_log("C++ exception \"%.200s\"; the game's calls on its stack:%s", what ? what : "?", calls);
    }
#endif
    // Only errors; C++ exceptions (0xE06D7363), debug strings and thread names are normal
    if (code < 0xC0000000 || t_walking || GetCurrentThreadId() == g_watchThread || InterlockedIncrement(&g_reported) > 32)
        return EXCEPTION_CONTINUE_SEARCH;

    char where[128];
    void *addr = ep->ExceptionRecord->ExceptionAddress;
    if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2)
    {
        ULONG_PTR op = ep->ExceptionRecord->ExceptionInformation[0];
        wl_log("exception 0x%08lX (access violation, %s %p) at %s", code, op == 0 ? "read" : op == 1 ? "write" : "execute",
               (void *)ep->ExceptionRecord->ExceptionInformation[1], wl_where(addr, where, sizeof where));
    }
    else
        wl_log("exception 0x%08lX at %s", code, wl_where(addr, where, sizeof where));

#ifdef _WIN64
    CONTEXT *c = ep->ContextRecord;
    wl_log("  rax=%016llx rbx=%016llx rcx=%016llx rdx=%016llx rsi=%016llx rdi=%016llx rsp=%016llx rbp=%016llx", c->Rax, c->Rbx, c->Rcx,
           c->Rdx, c->Rsi, c->Rdi, c->Rsp, c->Rbp);
#else
    CONTEXT *c = ep->ContextRecord;
    wl_log("  eax=%08lx ebx=%08lx ecx=%08lx edx=%08lx esi=%08lx edi=%08lx esp=%08lx ebp=%08lx", c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi,
           c->Edi, c->Esp, c->Ebp);
    // The game's calls that led there: return addresses into its code found on the stack (a
    // value right after a call instruction), innermost first, as the freeze report does
    {
        HMODULE exe = GetModuleHandleW(NULL);
        IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)((BYTE *)exe + ((IMAGE_DOS_HEADER *)exe)->e_lfanew);
        DWORD lo = (DWORD)exe + nt->OptionalHeader.BaseOfCode, hi = lo + nt->OptionalHeader.SizeOfCode;
        char calls[512];
        int len = 0, n = 0;
        const DWORD *sp = (const DWORD *)c->Esp;
        size_t end = readable_end((size_t)sp);
        for (int k = 0; k < 4096 && n < 24 && (size_t)(sp + k + 1) <= end; k++)
        {
            DWORD v = sp[k];
            if (v < lo + 6 || v >= hi)
                continue;
            const BYTE *r = (const BYTE *)v;
            if (r[-5] == 0xE8 || (r[-6] == 0xFF && (r[-5] & 0x38) == 0x10) || (r[-2] == 0xFF && (r[-1] & 0x38) == 0x10) ||
                (r[-3] == 0xFF && (r[-2] & 0x38) == 0x10))
            {
                len += snprintf(calls + len, sizeof calls - len, " +0x%lx", (unsigned long)(v - (DWORD)exe));
                n++;
            }
        }
        calls[len] = 0;
        wl_log("  the game's calls on its stack:%s", calls);
    }
#endif
    // The calls that led there (a frame without a frame pointer is skipped in 32 bits)
    void *calls[EXCEPTION_CALLS];
    log_calls("  calls: ", calls, walk_calls(*c, calls, EXCEPTION_CALLS));
    return EXCEPTION_CONTINUE_SEARCH; // the game's own handlers still run
}

static void on_invalid_parameter(const wchar_t *expr, const wchar_t *func, const wchar_t *file, unsigned int line, uintptr_t reserved)
{
    wl_log("windowsloader: CRT invalid parameter ignored");
}

// ------------------------------------------------------------------------------
// Freezes. Once the game presents frames, FREEZE_MS without one is logged with each of its
// threads: its name or where it started, where it stands and the calls that led there, so a game
// stuck waiting (a device's answer, a lock...) shows on what. Logged again FREEZE_AGAIN_MS later
// if still frozen: the threads that did not move are the stuck ones. The menu's pause is not one:
// it holds the game in its Present.
// ------------------------------------------------------------------------------

#define FREEZE_MS 5000
#define FREEZE_AGAIN_MS 10000
#define FREEZE_REPORTS 4 // in all, the log kept short
#define FREEZE_CALLS 32  // shown per thread

typedef LONG(NTAPI *NtQueryInformationThreadFn)(HANDLE, int, void *, ULONG, ULONG *);
typedef HRESULT(WINAPI *GetThreadDescriptionFn)(HANDLE, PWSTR *);

static __declspec(thread) unsigned g_fpu; // x86: for the thread that asks, the last read thread's x87 status word << 16 | tag word

// The end of the readable memory that holds p, 0 when p's is not: a walk kept inside makes no fault,
// which the game would see first with a handler of its own (Road Fighters 3D writes a report, and
// waits 6 s, at each)
static size_t readable_end(size_t p)
{
    MEMORY_BASIC_INFORMATION m;
    if (!VirtualQuery((void *)p, &m, sizeof m) || m.State != MEM_COMMIT || m.Protect & (PAGE_GUARD | PAGE_NOACCESS))
        return 0;
    return (size_t)m.BaseAddress + m.RegionSize;
}

// The calls from a context, innermost first; a stack moving under the walk or a bad one is caught
static int walk_calls(CONTEXT c, void **calls, int max)
{
    int n = 0;
    t_walking = 1;
    __try
    {
#ifdef _WIN64
        while (n < max && c.Rip)
        {
            calls[n++] = (void *)c.Rip;
            DWORD64 sp = c.Rsp, base;
            PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, NULL);
            if (f)
            {
                void *data;
                DWORD64 frame;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &data, &frame, NULL);
            }
            else
            {
                // A leaf: its caller's address is on top of the stack
                if (readable_end(c.Rsp) < c.Rsp + 8)
                    break;
                c.Rip = *(DWORD64 *)c.Rsp;
                c.Rsp += 8;
            }
            if (c.Rsp <= sp)
                break;
        }
#else
        // The frame pointers' chain: the frames without one are skipped
        g_fpu = (c.FloatSave.StatusWord & 0xffff) << 16 | (c.FloatSave.TagWord & 0xffff);
        calls[n++] = (void *)c.Eip;
        DWORD ebp = c.Ebp, from = c.Esp, end = readable_end(from); // the stack's own: the frames are in it
        if (!end) // esp itself lost: the frames alone
            end = readable_end(from = ebp);
        while (n < max && ebp >= from && !(ebp & 3) && end >= 8 && ebp <= end - 8)
        {
            DWORD *frame = (DWORD *)ebp;
            if (!frame[1])
                break;
            calls[n++] = (void *)frame[1];
            if (frame[0] <= ebp)
                break;
            ebp = frame[0];
        }
        // Optimized game code keeps no frame pointer, so the chain stops after one or two calls.
        // Then the stack itself is scanned for return addresses into the game's code (a value
        // right after a call instruction), the deeper callers in order: heuristic, but it names
        // the code that waits.
        if (n < max)
        {
            HMODULE exe = GetModuleHandleW(NULL);
            IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)((BYTE *)exe + ((IMAGE_DOS_HEADER *)exe)->e_lfanew);
            DWORD lo = (DWORD)exe + nt->OptionalHeader.BaseOfCode, hi = lo + nt->OptionalHeader.SizeOfCode;
            DWORD *sp = (DWORD *)from;
            for (int k = 0; k < 4096 && n < max && (size_t)(sp + k + 1) <= end; k++)
            {
                DWORD v = sp[k];
                if (v < lo + 6 || v >= hi)
                    continue;
                BYTE *r = (BYTE *)v;
                if (r[-5] == 0xE8 || (r[-6] == 0xFF && (r[-5] & 0x38) == 0x10) || (r[-2] == 0xFF && (r[-1] & 0x38) == 0x10) ||
                    (r[-3] == 0xFF && (r[-2] & 0x38) == 0x10))
                    calls[n++] = (void *)v;
            }
        }
#endif
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    t_walking = 0;
    return n;
}

static void log_calls(const char *prefix, void **calls, int n)
{
    char line[1600], where[128];
    int len = 0;
    for (int i = 0; i < n && len < (int)sizeof line - 130; i++)
        len += snprintf(line + len, sizeof line - len, "%s%s", i ? " < " : "", wl_where(calls[i], where, sizeof where));
    line[len] = 0;
    wl_log("%s%s", prefix, n ? line : "(not read)");
}

// Taken while a thread is held. The program's end kills the other threads: one killed there would
// leave the thread it holds, maybe the one that ends the program, held for good
static SRWLOCK g_holding = SRWLOCK_INIT;
static volatile LONG g_holdNone;

// The wait is bounded: a thread held in a driver may never be read, and the program must end all the
// same. The lock is not kept: the end may be asked twice, or crash, on this same thread
void wl_crash_hold_no_thread(void)
{
    InterlockedExchange(&g_holdNone, 1);
    for (int i = 0; i < 50; i++)
    {
        if (TryAcquireSRWLockExclusive(&g_holding))
        {
            ReleaseSRWLockExclusive(&g_holding);
            return;
        }
        Sleep(10);
    }
}

// The thread's calls, innermost first. It is held only while its registers are read: the walk,
// done after, may read a running thread's stack moving under it, its faults caught.
static int thread_calls(HANDLE t, void **calls, int max)
{
    CONTEXT c;
    memset(&c, 0, sizeof c);
    c.ContextFlags = CONTEXT_FULL | CONTEXT_FLOATING_POINT;
    AcquireSRWLockExclusive(&g_holding);
    BOOL ok = FALSE;
    if (!g_holdNone && SuspendThread(t) != (DWORD)-1)
    {
        ok = GetThreadContext(t, &c);
        ResumeThread(t);
    }
    ReleaseSRWLockExclusive(&g_holding);
    if (!ok)
        return 0;
    return walk_calls(c, calls, max);
}

int wl_crash_thread_calls(HANDLE thread, void **calls, int max)
{
    return thread_calls(thread, calls, max);
}

static void log_threads(void);
static NtQueryInformationThreadFn g_query;
static GetThreadDescriptionFn g_describe; // Windows 10 1607 and later

static DWORD WINAPI log_threads_once(LPVOID)
{
    static SRWLOCK one = SRWLOCK_INIT; // two watches may ask at once; a list that never ends holds no other
    if (!TryAcquireSRWLockExclusive(&one))
    {
        wl_log("  (being listed already)");
        return 0;
    }
    log_threads();
    ReleaseSRWLockExclusive(&one);
    return 0;
}

// On a thread of its own: reading a thread held in a driver may not come back, and the watch that
// asks must go on (ExitGame's keys)
void wl_crash_log_threads(void)
{
    HANDLE t = CreateThread(NULL, 0, log_threads_once, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
}

static void log_threads(void)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return;
    THREADENTRY32 te;
    te.dwSize = sizeof te;
    for (BOOL more = Thread32First(snap, &te); more; more = Thread32Next(snap, &te))
    {
        if (te.th32OwnerProcessID != GetCurrentProcessId() || te.th32ThreadID == GetCurrentThreadId())
            continue;
        HANDLE t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
        if (!t)
            continue;

        char name[160] = "", where[128];
        PWSTR desc = NULL;
        if (g_describe && SUCCEEDED(g_describe(t, &desc)) && desc && desc[0])
        {
            char u[128];
            snprintf(name, sizeof name, "\"%s\"", wl_u8(desc, u, sizeof u));
        }
        if (desc)
            LocalFree(desc);
        void *start = NULL;
        if (!name[0] && g_query && g_query(t, 9 /* ThreadQuerySetWin32StartAddress */, &start, sizeof start, NULL) == 0 && start)
            snprintf(name, sizeof name, "from %s", wl_where(start, where, sizeof where));

        void *calls[FREEZE_CALLS];
        int n = thread_calls(t, calls, FREEZE_CALLS);
        CloseHandle(t);
        char line[1600];
        int len = 0;
        for (int i = 0; i < n && len < (int)sizeof line - 130; i++)
            len += snprintf(line + len, sizeof line - len, "%s%s", i ? " < " : "", wl_where(calls[i], where, sizeof where));
        line[len] = 0;
#ifdef _WIN64
        wl_log("  thread %lu %s: %s", te.th32ThreadID, name, n ? line : "(not read)");
#else
        // x87 status (TOP = bits 11..13) and tag word: a stack left full turns float compares false
        wl_log("  thread %lu %s [x87 sw=%04x tw=%04x]: %s", te.th32ThreadID, name, g_fpu >> 16, g_fpu & 0xffff,
               n ? line : "(not read)");
#endif
    }
    CloseHandle(snap);
}

static DWORD WINAPI freeze_watch(LPVOID param)
{
    g_watchThread = GetCurrentThreadId();
    unsigned last = 0;
    DWORD since = GetTickCount(), next = FREEZE_MS;
    int reports = 0;
    for (;;)
    {
        Sleep(500);
        unsigned frames = wl_d3d9_frames();
        DWORD now = GetTickCount();
        if (frames != last || !frames || wl_menu_is_open())
        {
            if (next > FREEZE_MS)
                wl_log("freeze: frames presented again after %lu ms", now - since);
            last = frames;
            since = now;
            next = FREEZE_MS;
            continue;
        }
        if (now - since >= next)
        {
            if (reports++ < FREEZE_REPORTS)
            {
                wl_log("freeze: no frame for %lu ms (%u presented), the threads:", now - since, frames);
                wl_crash_log_threads();
            }
            next += FREEZE_AGAIN_MS;
        }
    }
}

void wl_crash_init(void)
{
    AddVectoredExceptionHandler(1, on_exception);
    _set_invalid_parameter_handler(on_invalid_parameter);
    g_query = (NtQueryInformationThreadFn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread");
    g_describe = (GetThreadDescriptionFn)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription");
    CloseHandle(CreateThread(NULL, 0, freeze_watch, NULL, 0, NULL));
}
