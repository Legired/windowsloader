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

// Direct3D 11 and DXGI: logs the device and the swap chain the game asks for, keeps the swap
// chain in a window (windowed mode: no exclusive full screen, the display mode stays, DXGI's own
// Alt+Enter off) and counts the frames. COM methods hooked through the vtables, once each. A game
// may create its swap chain from the factory of its device's adapter (Daytona Championship USA)
// rather than from CreateDXGIFactory: that factory is hooked as soon as the device exists.

#include <windows.h>
#include <stdlib.h>
#include <d3d11.h>
#include <d3d10.h>
#include <dxgi1_4.h>
#include <dwmapi.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>

#include "agent.h"
#include "display.h"
#include "hooks.h"
#include "log.h"
#include "menu.h"
#include "settings.h"
#include "vscreen.h"

enum
{
    SLOT_FACTORY_MAKEWINDOWASSOCIATION = 8,
    SLOT_FACTORY_CREATESWAPCHAIN = 10,
    SLOT_FACTORY2_CREATESWAPCHAINFORHWND = 15,
    SLOT_SWAPCHAIN_PRESENT = 8,
    SLOT_SWAPCHAIN_SETFULLSCREENSTATE = 10,
    SLOT_SWAPCHAIN_RESIZEBUFFERS = 13,
    SLOT_ADAPTER_ENUMOUTPUTS = 7,
    SLOT_DEVICE_CREATEBUFFER = 3,
    SLOT_DEVICE_CREATETEXTURE2D = 5,
    SLOT_DEVICE_CREATEVERTEXSHADER = 12,
    SLOT_DEVICE_CREATEGEOMETRYSHADER = 13,
    SLOT_DEVICE_CREATEPIXELSHADER = 15,
    SLOT_DEVICE_CREATEHULLSHADER = 16,
    SLOT_DEVICE_CREATEDOMAINSHADER = 17,
    SLOT_DEVICE_CREATECOMPUTESHADER = 18,
};

// What the resources the game has made take, by usage (default, immutable, dynamic, staging), those
// released since still counted: the dynamic and staging ones live in the game's own address space
static volatile LONGLONG g_resBytes[4];
static volatile LONG g_resCount[4];

static void count_resource(D3D11_USAGE usage, unsigned long long bytes)
{
    int u = usage >= 0 && usage < 4 ? (int)usage : 0;
    InterlockedExchangeAdd64(&g_resBytes[u], (LONGLONG)bytes);
    InterlockedIncrement(&g_resCount[u]);
}

static unsigned format_bits(DXGI_FORMAT f)
{
    if (f >= DXGI_FORMAT_BC1_TYPELESS && f <= DXGI_FORMAT_BC1_UNORM_SRGB)
        return 4;
    if (f >= DXGI_FORMAT_BC4_TYPELESS && f <= DXGI_FORMAT_BC4_SNORM)
        return 4;
    if ((f >= DXGI_FORMAT_BC2_TYPELESS && f <= DXGI_FORMAT_BC3_UNORM_SRGB) || (f >= DXGI_FORMAT_BC5_TYPELESS && f <= DXGI_FORMAT_BC5_SNORM) ||
        (f >= DXGI_FORMAT_BC6H_TYPELESS && f <= DXGI_FORMAT_BC7_UNORM_SRGB))
        return 8;
    if (f >= DXGI_FORMAT_R32G32B32A32_TYPELESS && f <= DXGI_FORMAT_R32G32B32A32_SINT)
        return 128;
    if (f >= DXGI_FORMAT_R16G16B16A16_TYPELESS && f <= DXGI_FORMAT_X32_TYPELESS_G8X24_UINT)
        return 64;
    if (f >= DXGI_FORMAT_R8G8_TYPELESS && f <= DXGI_FORMAT_R16_SINT)
        return 16;
    if (f >= DXGI_FORMAT_R8_TYPELESS && f <= DXGI_FORMAT_A8_UNORM)
        return 8;
    return 32;
}

static HRESULT(STDMETHODCALLTYPE *oCreateTexture2D)(ID3D11Device *, const D3D11_TEXTURE2D_DESC *, const D3D11_SUBRESOURCE_DATA *, ID3D11Texture2D **);
static HRESULT STDMETHODCALLTYPE hCreateTexture2D(ID3D11Device *dev, const D3D11_TEXTURE2D_DESC *d, const D3D11_SUBRESOURCE_DATA *init, ID3D11Texture2D **out)
{
    HRESULT hr = oCreateTexture2D(dev, d, init, out);
    if (SUCCEEDED(hr) && d && !wl_busy())
    {
        unsigned long long px = 0, w = d->Width, h = d->Height;
        for (UINT m = 0; m < (d->MipLevels ? d->MipLevels : 1); m++, w = w > 1 ? w / 2 : 1, h = h > 1 ? h / 2 : 1)
            px += w * h;
        count_resource(d->Usage, px * d->ArraySize * (d->SampleDesc.Count ? d->SampleDesc.Count : 1) * format_bits(d->Format) / 8);
    }
    return hr;
}

static HRESULT(STDMETHODCALLTYPE *oCreateBuffer)(ID3D11Device *, const D3D11_BUFFER_DESC *, const D3D11_SUBRESOURCE_DATA *, ID3D11Buffer **);
static HRESULT STDMETHODCALLTYPE hCreateBuffer(ID3D11Device *dev, const D3D11_BUFFER_DESC *d, const D3D11_SUBRESOURCE_DATA *init, ID3D11Buffer **out)
{
    HRESULT hr = oCreateBuffer(dev, d, init, out);
    if (SUCCEEDED(hr) && d && !wl_busy())
        count_resource(d->Usage, d->ByteWidth);
    return hr;
}

// A frame over 100 ms has two usual causes the log cannot otherwise tell apart: the driver compiling
// a shader the game makes the first time it needs it, and the managed runtime's garbage collection
// (Mono: Unity). Each is timed, added up between two frames and given with the slow frame.
static double qpc_ms(LONGLONG ticks)
{
    static LARGE_INTEGER f;
    if (!f.QuadPart)
        QueryPerformanceFrequency(&f);
    return (double)ticks * 1000.0 / (double)f.QuadPart;
}

static LONGLONG qpc_now(void)
{
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return c.QuadPart;
}

// [Display] FRAME_STATS: what follows costs a little at each frame, and holds the game's threads for
// a moment in a slow one: only when asked
static int frame_stats(void)
{
    static int on = -1;
    if (on < 0)
        on = wl_settings_get_bool("Display", "FRAME_STATS", 0) != 0;
    return on;
}

static volatile LONGLONG g_shaderTicks, g_gcTicks;
static volatile LONG g_shaderCount, g_gcCount;
static volatile LONG g_shaderLogged, g_gcLogged; // apart: a loading's shaders leave the collections their lines

// One slow shader or collection logged as it happens: which kind, against the frame that waits for it
static void timed(volatile LONGLONG *ticks, volatile LONG *count, volatile LONG *logged, LONGLONG took, const char *what)
{
    InterlockedExchangeAdd64(ticks, took);
    InterlockedIncrement(count);
    const double ms = qpc_ms(took);
    if (ms >= 50 && InterlockedIncrement(logged) <= 50)
        wl_log("frame time: %s took %.0f ms (thread %lu)", what, ms, GetCurrentThreadId());
}

// Every shader kind but the geometry shader with stream output has this shape
typedef HRESULT(STDMETHODCALLTYPE *CreateShaderFn)(ID3D11Device *, const void *, SIZE_T, ID3D11ClassLinkage *, void **);
static CreateShaderFn oCreateShader[6];
static const char *const SHADER_KIND[6] = {"a vertex shader", "a geometry shader", "a pixel shader", "a hull shader", "a domain shader",
                                          "a compute shader"};

template <int K> static HRESULT STDMETHODCALLTYPE hCreateShader(ID3D11Device *dev, const void *code, SIZE_T len, ID3D11ClassLinkage *link, void **out)
{
    const LONGLONG t0 = qpc_now();
    HRESULT hr = oCreateShader[K](dev, code, len, link, out);
    timed(&g_shaderTicks, &g_shaderCount, &g_shaderLogged, qpc_now() - t0, SHADER_KIND[K]);
    return hr;
}

// Mono's profiler interface (mono/metadata/profiler.h): a profiler made once the runtime runs gets
// the collections from then on. Unity's incremental Boehm collector gives no start and end of a
// collection, only the game's threads stopped and started again: what the game waits for
enum
{
    MONO_GC_EVENT_PRE_STOP_WORLD = 6,
    MONO_GC_EVENT_POST_START_WORLD = 9,
};
typedef void *(*MonoProfilerCreateFn)(void *);
typedef void (*MonoGcEventFn)(void *, int, unsigned, int);
typedef void (*MonoSetGcEventFn)(void *, MonoGcEventFn);
static LONGLONG g_gcStart;

static void gc_event(void *, int event, unsigned, int)
{
    if (event == MONO_GC_EVENT_PRE_STOP_WORLD)
        g_gcStart = qpc_now();
    else if (event == MONO_GC_EVENT_POST_START_WORLD && g_gcStart)
    {
        timed(&g_gcTicks, &g_gcCount, &g_gcLogged, qpc_now() - g_gcStart, "a garbage collection");
        g_gcStart = 0;
    }
}

// Asked at each 10 s line until Mono is there
static void watch_mono_gc(void)
{
    static int done;
    if (done)
        return;
    HMODULE m = GetModuleHandleW(L"mono-2.0-bdwgc.dll");
    if (!m)
        m = GetModuleHandleW(L"mono-2.0-sgen.dll");
    if (!m)
        return;
    done = 1;
    MonoProfilerCreateFn create = (MonoProfilerCreateFn)GetProcAddress(m, "mono_profiler_create");
    MonoSetGcEventFn set = (MonoSetGcEventFn)GetProcAddress(m, "mono_profiler_set_gc_event_callback");
    static char profiler; // Mono's MonoProfiler is the caller's own: nothing in it
    void *handle = create && set ? create(&profiler) : NULL;
    if (handle)
        set(handle, gc_event);
    wl_log("frame time: Mono's garbage collection pauses %s", handle ? "timed" : "not timed (no profiler interface)");
}

// Neither may explain a slow frame: where the presenting thread and the window's are is then read
// every 40 ms while it lasts, and logged once it is over. All the threads' list is too slow for a
// frame of 300 ms: asked once a slow frame, for what the two wait for
#define SLOW_FIRST_MS 120
#define SLOW_STEP_MS 40
#define SLOW_SAMPLES 8
#define SLOW_CALLS 24
#define SLOW_REPORTS 5 // a minute: a loading does not use up those of a race

// Mono names its methods to its own threads only, and its garbage collector stops those. One of them
// that holds other threads could hold the collector's while it is stopped by it, neither ever going
// on: the calls are named by a thread apart, which holds none. It lasts one report: Mono's detach
// leaves the thread to the collector, only its end takes it away
static struct
{
    void *(*root)(void);
    void *(*attach)(void *);
    void (*detach)(void *);
    char *(*pmip)(void *);
    void (*release)(void *);
} g_mono;

static void *mono_enter(void)
{
    if (!g_mono.root)
    {
        HMODULE m = GetModuleHandleW(L"mono-2.0-bdwgc.dll");
        if (!m)
            return NULL;
        g_mono.attach = (void *(*)(void *))GetProcAddress(m, "mono_thread_attach");
        g_mono.detach = (void (*)(void *))GetProcAddress(m, "mono_thread_detach");
        g_mono.pmip = (char *(*)(void *))GetProcAddress(m, "mono_pmip");
        g_mono.release = (void (*)(void *))GetProcAddress(m, "mono_free");
        if (!g_mono.attach || !g_mono.detach || !g_mono.pmip || !g_mono.release)
            return NULL;
        g_mono.root = (void *(*)(void))GetProcAddress(m, "mono_get_root_domain");
    }
    void *domain = g_mono.root ? g_mono.root() : NULL;
    return domain ? g_mono.attach(domain) : NULL;
}

// A call for the log: compiled by Mono (named: the thread is Mono's now), it is in no module
static const char *call_name(int named, void *call, char *buf, size_t size)
{
    HMODULE m = NULL;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)call, &m))
        return wl_where(call, buf, size);
    char *name = named ? g_mono.pmip(call) : NULL;
    if (!name)
        return wl_where(call, buf, size);
    const char *from = name;
    while (*from == ' ')
        from++;
    snprintf(buf, size, "%s", from);
    g_mono.release(name);
    // "Class:Method (args) + 0x12 (start end) [domain]": the method is enough
    char *end = strstr(buf, " + 0x");
    if (end)
        *end = 0;
    end = strstr(buf, " (");
    if (end)
        *end = 0;
    return buf;
}

static volatile LONGLONG g_lastPresentTick; // the last frame's end, moved by the time the menu was open
static volatile LONG g_framesDone;
static volatile LONG g_inPresent;
static volatile LONG g_presentThread;
static volatile LONG g_inMenu; // from the menu's opening to the game going on, its sound back

typedef struct
{
    double ms;
    int inPresent, n[2];
    void *calls[2][SLOW_CALLS];
} SlowSample;

static SlowSample g_slow[SLOW_SAMPLES];
static int g_slowCount;

static DWORD WINAPI log_slow_samples(LPVOID)
{
    const SlowSample *const s = g_slow;
    const int count = g_slowCount;
    static const char *const who[2] = {"presenting", "window's"};
    void *mono = mono_enter();
    for (int k = 0; k < count; k++)
        for (int i = 0; i < 2; i++)
        {
            char line[1700], where[128]; // within what the log takes in a line
            int len = 0;
            line[0] = 0;
            for (int j = 0; j < s[k].n[i] && len < (int)sizeof line - 135; j++)
                len += snprintf(line + len, sizeof line - len, "%s%s", j ? " < " : "", call_name(mono != NULL, s[k].calls[i][j], where, sizeof where));
            if (len)
                wl_log("frame time:   at %.0f ms, %s Present, the %s thread: %s", s[k].ms, s[k].inPresent ? "in" : "outside", who[i], line);
        }
    if (mono)
        g_mono.detach(mono);
    return 0;
}

static DWORD WINAPI slow_frame_watch(LPVOID)
{
    SlowSample *const s = g_slow;
    HANDLE t[2] = {NULL, NULL};
    DWORD id[2] = {0, 0};
    LONG seen = 0;
    int count = 0, reports = 0;
    ULONGLONG minute = GetTickCount64();
    for (;;)
    {
        Sleep(10);
        const LONG done = g_framesDone;
        if (done != seen)
        {
            if (count)
            {
                g_slowCount = count;
                HANDLE namer = CreateThread(NULL, 0, log_slow_samples, NULL, 0, NULL);
                if (namer)
                {
                    WaitForSingleObject(namer, INFINITE);
                    CloseHandle(namer);
                }
            }
            count = 0;
            seen = done;
            continue;
        }
        if (GetTickCount64() - minute >= 60000)
        {
            minute = GetTickCount64();
            reports = 0;
        }
        if (g_inMenu || count == SLOW_SAMPLES || (!count && reports == SLOW_REPORTS))
            continue;
        const double ms = qpc_ms(qpc_now() - InterlockedCompareExchange64(&g_lastPresentTick, 0, 0));
        if (ms < SLOW_FIRST_MS + count * SLOW_STEP_MS)
            continue;
        if (!count)
        {
            // The game may present from another thread than at its start (a loading's), or change windows
            HWND wnd = wl_display_hwnd();
            const DWORD owner = wnd ? GetWindowThreadProcessId(wnd, NULL) : 0;
            DWORD now[2] = {(DWORD)g_presentThread, owner};
            if (now[1] == now[0])
                now[1] = 0;
            for (int i = 0; i < 2; i++)
                if (now[i] != id[i])
                {
                    if (t[i])
                        CloseHandle(t[i]);
                    id[i] = now[i];
                    t[i] = now[i] ? OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, now[i]) : NULL;
                }
            wl_log("frame time: no frame for %.0f ms: thread %lu presents, thread %lu has the window (0: not known)", ms, id[0], owner);
            reports++;
        }
        s[count].ms = ms;
        s[count].inPresent = g_inPresent != 0;
        for (int i = 0; i < 2; i++)
            s[count].n[i] = t[i] ? wl_crash_thread_calls(t[i], s[count].calls[i], SLOW_CALLS) : 0;
        if (!count++)
            wl_crash_log_threads();
    }
}

// What the process did since the last call: its CPU time, its page faults, what it read
typedef struct
{
    double cpuMs;
    unsigned faults;
    unsigned long long readKB;
} Spent;

static Spent spent_since_last(void)
{
    static ULONGLONG lastCpu, lastRead;
    static DWORD lastFaults;
    FILETIME c, e, k, u;
    PROCESS_MEMORY_COUNTERS m;
    IO_COUNTERS io;
    ULONGLONG cpu = lastCpu, read = lastRead;
    DWORD faults = lastFaults;
    if (GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u))
        cpu = ((ULONGLONG)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((ULONGLONG)u.dwHighDateTime << 32 | u.dwLowDateTime);
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m))
        faults = m.PageFaultCount;
    if (GetProcessIoCounters(GetCurrentProcess(), &io))
        read = io.ReadTransferCount;
    Spent s = {(double)(cpu - lastCpu) / 10000.0, faults - lastFaults, (read - lastRead) >> 10};
    lastCpu = cpu;
    lastFaults = faults;
    lastRead = read;
    return s;
}

// The graphics memory the game holds against what Windows leaves it: over it, textures move to the
// PC's memory and back
static void log_video_memory(IDXGISwapChain *sc)
{
    IDXGIDevice *dx = NULL;
    IDXGIAdapter *ad = NULL;
    IDXGIAdapter3 *ad3 = NULL;
    DXGI_QUERY_VIDEO_MEMORY_INFO own, shared;
    if (SUCCEEDED(sc->GetDevice(__uuidof(IDXGIDevice), (void **)&dx)) && SUCCEEDED(dx->GetAdapter(&ad)) &&
        SUCCEEDED(ad->QueryInterface(__uuidof(IDXGIAdapter3), (void **)&ad3)) &&
        SUCCEEDED(ad3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &own)) &&
        SUCCEEDED(ad3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &shared)))
        wl_log("frame time: graphics memory %llu MB used of %llu MB, %llu MB in the PC's", own.CurrentUsage >> 20, own.Budget >> 20,
               shared.CurrentUsage >> 20);
    if (ad3)
        ad3->Release();
    if (ad)
        ad->Release();
    if (dx)
        dx->Release();
}

static void hook_device(ID3D11Device *dev)
{
    static int done;
    if (done || !dev)
        return;
    done = 1;
    void **vt = *(void ***)dev;
    wl_hook_code(vt[SLOT_DEVICE_CREATETEXTURE2D], (void *)hCreateTexture2D, (void **)&oCreateTexture2D, "ID3D11Device::CreateTexture2D");
    wl_hook_code(vt[SLOT_DEVICE_CREATEBUFFER], (void *)hCreateBuffer, (void **)&oCreateBuffer, "ID3D11Device::CreateBuffer");
    if (!frame_stats())
        return;
    wl_hook_code(vt[SLOT_DEVICE_CREATEVERTEXSHADER], (void *)hCreateShader<0>, (void **)&oCreateShader[0], "ID3D11Device::CreateVertexShader");
    wl_hook_code(vt[SLOT_DEVICE_CREATEGEOMETRYSHADER], (void *)hCreateShader<1>, (void **)&oCreateShader[1], "ID3D11Device::CreateGeometryShader");
    wl_hook_code(vt[SLOT_DEVICE_CREATEPIXELSHADER], (void *)hCreateShader<2>, (void **)&oCreateShader[2], "ID3D11Device::CreatePixelShader");
    wl_hook_code(vt[SLOT_DEVICE_CREATEHULLSHADER], (void *)hCreateShader<3>, (void **)&oCreateShader[3], "ID3D11Device::CreateHullShader");
    wl_hook_code(vt[SLOT_DEVICE_CREATEDOMAINSHADER], (void *)hCreateShader<4>, (void **)&oCreateShader[4], "ID3D11Device::CreateDomainShader");
    wl_hook_code(vt[SLOT_DEVICE_CREATECOMPUTESHADER], (void *)hCreateShader<5>, (void **)&oCreateShader[5], "ID3D11Device::CreateComputeShader");
}

static void log_desc(const char *what, const DXGI_SWAP_CHAIN_DESC *d)
{
    if (!d)
        return;
    wl_log("%s: %ux%u format=%d refresh=%u/%u buffers=%u msaa=%u/%u window=%p windowed=%d swap=%d flags=0x%x", what, d->BufferDesc.Width,
           d->BufferDesc.Height, d->BufferDesc.Format, d->BufferDesc.RefreshRate.Numerator, d->BufferDesc.RefreshRate.Denominator, d->BufferCount,
           d->SampleDesc.Count, d->SampleDesc.Quality, d->OutputWindow, d->Windowed, d->SwapEffect, d->Flags);
}

// ------------------------------------------------------------------------------
// IDXGISwapChain
// ------------------------------------------------------------------------------

// A Direct3D 10 game's swap chain (Mario Kart Arcade GP DX): its buffer also reads as a Direct3D 11
// texture, but a copy through a Direct3D 11 context runs before the game's own commands, still in
// its Direct3D 10 device (a black picture): its pictures are read through that device
static int is_d3d10(IDXGISwapChain *sc)
{
    ID3D10Device *dev = NULL;
    if (FAILED(sc->GetDevice(__uuidof(ID3D10Device), (void **)&dev)) || !dev)
        return 0;
    dev->Release();
    return 1;
}

static void take_pending_shot10(IDXGISwapChain *sc, const char *path)
{
    ID3D10Texture2D *bb = NULL, *staging = NULL;
    ID3D10Device *dev = NULL;
    int ok = 0;
    if (SUCCEEDED(sc->GetBuffer(0, __uuidof(ID3D10Texture2D), (void **)&bb)))
    {
        D3D10_TEXTURE2D_DESC d, s;
        bb->GetDesc(&d);
        bb->GetDevice(&dev);
        int rgba = d.Format == DXGI_FORMAT_R8G8B8A8_UNORM || d.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        s = d;
        s.MipLevels = 1;
        s.ArraySize = 1;
        s.MiscFlags = 0;
        s.BindFlags = 0;
        s.Usage = D3D10_USAGE_STAGING;
        s.CPUAccessFlags = D3D10_CPU_ACCESS_READ;
        D3D10_MAPPED_TEXTURE2D m;
        if (d.SampleDesc.Count == 1 && SUCCEEDED(dev->CreateTexture2D(&s, NULL, &staging)))
        {
            dev->CopyResource(staging, bb);
            if (SUCCEEDED(staging->Map(0, D3D10_MAP_READ, 0, &m)))
            {
                ok = wl_write_bmp(path, (const unsigned char *)m.pData, (int)m.RowPitch, (int)d.Width, (int)d.Height, rgba);
                staging->Unmap(0);
            }
        }
        if (!ok)
            wl_log("shot: Direct3D 10 back buffer %ux%u format %d msaa %u not read", d.Width, d.Height, d.Format, d.SampleDesc.Count);
    }
    if (staging)
        staging->Release();
    if (dev)
        dev->Release();
    if (bb)
        bb->Release();
    wl_shot_done(ok);
}

// The picture the agent asked for: the back buffer about to be presented, through a staging copy
void wl_d3d11_take_pending_shot(IDXGISwapChain *sc)
{
    const char *path = wl_shot_pending();
    if (!path)
        return;
    if (is_d3d10(sc))
    {
        take_pending_shot10(sc, path);
        return;
    }
    ID3D11Texture2D *bb = NULL, *resolved = NULL, *staging = NULL;
    ID3D11Device *dev = NULL;
    ID3D11DeviceContext *ctx = NULL;
    int ok = 0;
    const char *step = "GetBuffer";
    HRESULT hr = sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&bb);
    D3D11_TEXTURE2D_DESC d;
    memset(&d, 0, sizeof d);
    if (SUCCEEDED(hr))
    {
        bb->GetDesc(&d);
        bb->GetDevice(&dev);
        dev->GetImmediateContext(&ctx);
        int rgba = d.Format == DXGI_FORMAT_R8G8B8A8_UNORM || d.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        int bgra = d.Format == DXGI_FORMAT_B8G8R8A8_UNORM || d.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || d.Format == DXGI_FORMAT_B8G8R8X8_UNORM;
        int ten = d.Format == DXGI_FORMAT_R10G10B10A2_UNORM; // DiRT Showdown's: 10 bits a channel, made 8 for the file
        ID3D11Texture2D *src = bb;
        D3D11_TEXTURE2D_DESC s = d;
        s.MipLevels = 1;
        s.ArraySize = 1;
        s.SampleDesc.Count = 1;
        s.SampleDesc.Quality = 0;
        s.MiscFlags = 0;
        step = "format";
        hr = E_FAIL;
        if (rgba || bgra || ten)
        {
            // A multisampled back buffer is resolved first
            if (d.SampleDesc.Count > 1)
            {
                s.Usage = D3D11_USAGE_DEFAULT;
                s.BindFlags = 0;
                s.CPUAccessFlags = 0;
                if (SUCCEEDED(dev->CreateTexture2D(&s, NULL, &resolved)))
                {
                    ctx->ResolveSubresource(resolved, 0, bb, 0, d.Format);
                    src = resolved;
                }
            }
            s.Usage = D3D11_USAGE_STAGING;
            s.BindFlags = 0;
            s.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            step = "CreateTexture2D";
            hr = dev->CreateTexture2D(&s, NULL, &staging);
            D3D11_MAPPED_SUBRESOURCE m;
            if (SUCCEEDED(hr))
            {
                ctx->CopyResource(staging, src);
                step = "Map";
                hr = ctx->Map(staging, 0, D3D11_MAP_READ, 0, &m);
            }
            if (SUCCEEDED(hr))
            {
                step = "writing the file";
                if (ten)
                {
                    unsigned char *pixels = (unsigned char *)malloc((size_t)d.Width * d.Height * 4);
                    if (pixels)
                    {
                        for (UINT y = 0; y < d.Height; y++)
                        {
                            const UINT *row = (const UINT *)((const unsigned char *)m.pData + (size_t)y * m.RowPitch);
                            unsigned char *out = pixels + (size_t)y * d.Width * 4;
                            for (UINT x = 0; x < d.Width; x++)
                            {
                                UINT v = row[x];
                                out[x * 4] = (unsigned char)((v & 0x3FF) >> 2);
                                out[x * 4 + 1] = (unsigned char)(((v >> 10) & 0x3FF) >> 2);
                                out[x * 4 + 2] = (unsigned char)(((v >> 20) & 0x3FF) >> 2);
                                out[x * 4 + 3] = 255;
                            }
                        }
                        ok = wl_write_bmp(path, pixels, (int)d.Width * 4, (int)d.Width, (int)d.Height, 1);
                        free(pixels);
                    }
                }
                else
                    ok = wl_write_bmp(path, (const unsigned char *)m.pData, (int)m.RowPitch, (int)d.Width, (int)d.Height, rgba);
                ctx->Unmap(staging, 0);
            }
        }
    }
    if (!ok)
        wl_log("shot: %s failed (0x%08lx), back buffer %ux%u format %d msaa %u", step, hr, d.Width, d.Height, d.Format, d.SampleDesc.Count);
    if (staging)
        staging->Release();
    if (resolved)
        resolved->Release();
    if (ctx)
        ctx->Release();
    if (dev)
        dev->Release();
    if (bb)
        bb->Release();
    wl_shot_done(ok);
}

// ------------------------------------------------------------------------------
// The picture copied into the window by GDI (display.h, PRESENT = GDI): the back buffer read back
// through a staging texture, drawn into the game's window; the swap chain presents into its hidden
// child window
// ------------------------------------------------------------------------------

static ID3D11Device *g_gdiDev;
static ID3D11Texture2D *g_gdiStaging, *g_gdiResolved;
static D3D11_TEXTURE2D_DESC g_gdiDesc;
static unsigned char *g_gdiPixels;

static void gdi_release(void)
{
    if (g_gdiStaging)
        g_gdiStaging->Release();
    if (g_gdiResolved)
        g_gdiResolved->Release();
    g_gdiStaging = g_gdiResolved = NULL;
    free(g_gdiPixels);
    g_gdiPixels = NULL;
}

// The 32-bit formats made BGRX, as StretchDIBits takes them: R and B swapped, or 10 bits a channel
// brought to 8 (DiRT Showdown); NULL when the rows can be drawn as they are
static const void *to_bgrx(const void *data, UINT pitch, UINT w, UINT h, int rgba, int ten, int *outPitch)
{
    if (!rgba && !ten)
    {
        *outPitch = (int)pitch;
        return data;
    }
    if (!g_gdiPixels)
        return NULL;
    for (UINT y = 0; y < h; y++)
    {
        const UINT *row = (const UINT *)((const unsigned char *)data + (size_t)y * pitch);
        UINT *out = (UINT *)(g_gdiPixels + (size_t)y * w * 4);
        for (UINT x = 0; x < w; x++)
        {
            UINT v = row[x];
            out[x] = ten ? ((v >> 22 & 0xFF) | (v >> 12 & 0xFF) << 8 | (v >> 2 & 0xFF) << 16) : ((v >> 16 & 0xFF) | (v & 0xFF00) | (v & 0xFF) << 16);
        }
    }
    *outPitch = (int)w * 4;
    return g_gdiPixels;
}

// A Direct3D 10 swap chain (Mario Kart Arcade GP DX): its buffer is not a Direct3D 11 texture
static ID3D10Texture2D *g_gdiStaging10, *g_gdiResolved10;
static ID3D10Device *g_gdiDev10;
static D3D10_TEXTURE2D_DESC g_gdiDesc10;

static void gdi_copy10(IDXGISwapChain *sc)
{
    ID3D10Texture2D *bb = NULL;
    if (FAILED(sc->GetBuffer(0, __uuidof(ID3D10Texture2D), (void **)&bb)))
        return;
    D3D10_TEXTURE2D_DESC d;
    bb->GetDesc(&d);
    int rgba = d.Format == DXGI_FORMAT_R8G8B8A8_UNORM || d.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    int bgra = d.Format == DXGI_FORMAT_B8G8R8A8_UNORM || d.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || d.Format == DXGI_FORMAT_B8G8R8X8_UNORM;
    int ten = d.Format == DXGI_FORMAT_R10G10B10A2_UNORM;
    ID3D10Device *dev = NULL;
    bb->GetDevice(&dev);
    if ((rgba || bgra || ten) && (!g_gdiStaging10 || dev != g_gdiDev10 || d.Width != g_gdiDesc10.Width || d.Height != g_gdiDesc10.Height ||
                                  d.Format != g_gdiDesc10.Format || d.SampleDesc.Count != g_gdiDesc10.SampleDesc.Count))
    {
        if (g_gdiStaging10)
            g_gdiStaging10->Release();
        if (g_gdiResolved10)
            g_gdiResolved10->Release();
        g_gdiStaging10 = g_gdiResolved10 = NULL;
        free(g_gdiPixels);
        g_gdiPixels = NULL;
        g_gdiDev10 = dev;
        g_gdiDesc10 = d;
        D3D10_TEXTURE2D_DESC s = d;
        s.MipLevels = 1;
        s.ArraySize = 1;
        s.SampleDesc.Count = 1;
        s.SampleDesc.Quality = 0;
        s.MiscFlags = 0;
        s.BindFlags = 0;
        if (d.SampleDesc.Count > 1)
        {
            s.Usage = D3D10_USAGE_DEFAULT;
            s.CPUAccessFlags = 0;
            dev->CreateTexture2D(&s, NULL, &g_gdiResolved10);
        }
        s.Usage = D3D10_USAGE_STAGING;
        s.CPUAccessFlags = D3D10_CPU_ACCESS_READ;
        dev->CreateTexture2D(&s, NULL, &g_gdiStaging10);
        if (!bgra)
            g_gdiPixels = (unsigned char *)malloc((size_t)d.Width * d.Height * 4);
        wl_log("display: the Direct3D 10 picture %ux%u (format %d) copied by GDI", d.Width, d.Height, d.Format);
    }
    D3D10_MAPPED_TEXTURE2D m;
    if ((rgba || bgra || ten) && g_gdiStaging10)
    {
        ID3D10Texture2D *src = bb;
        if (g_gdiResolved10)
        {
            dev->ResolveSubresource(g_gdiResolved10, 0, bb, 0, d.Format);
            src = g_gdiResolved10;
        }
        dev->CopyResource(g_gdiStaging10, src);
        if (SUCCEEDED(g_gdiStaging10->Map(0, D3D10_MAP_READ, 0, &m)))
        {
            int pitch;
            const void *pixels = to_bgrx(m.pData, m.RowPitch, d.Width, d.Height, rgba, ten, &pitch);
            if (pixels)
                wl_display_gdi_draw(pixels, pitch, (int)d.Width, (int)d.Height, 32, 0);
            g_gdiStaging10->Unmap(0);
        }
    }
    dev->Release();
    bb->Release();
}

static void gdi_copy(IDXGISwapChain *sc)
{
    ID3D11Texture2D *bb = NULL;
    if (is_d3d10(sc) || FAILED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&bb)))
    {
        gdi_copy10(sc);
        return;
    }
    D3D11_TEXTURE2D_DESC d;
    bb->GetDesc(&d);
    int rgba = d.Format == DXGI_FORMAT_R8G8B8A8_UNORM || d.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    int bgra = d.Format == DXGI_FORMAT_B8G8R8A8_UNORM || d.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || d.Format == DXGI_FORMAT_B8G8R8X8_UNORM;
    int ten = d.Format == DXGI_FORMAT_R10G10B10A2_UNORM;
    ID3D11Device *dev = NULL;
    ID3D11DeviceContext *ctx = NULL;
    bb->GetDevice(&dev);
    dev->GetImmediateContext(&ctx);
    if ((rgba || bgra || ten) && (!g_gdiStaging || dev != g_gdiDev || d.Width != g_gdiDesc.Width || d.Height != g_gdiDesc.Height ||
                                  d.Format != g_gdiDesc.Format || d.SampleDesc.Count != g_gdiDesc.SampleDesc.Count))
    {
        gdi_release();
        g_gdiDev = dev;
        g_gdiDesc = d;
        D3D11_TEXTURE2D_DESC s = d;
        s.MipLevels = 1;
        s.ArraySize = 1;
        s.SampleDesc.Count = 1;
        s.SampleDesc.Quality = 0;
        s.MiscFlags = 0;
        s.BindFlags = 0;
        if (d.SampleDesc.Count > 1)
        {
            s.Usage = D3D11_USAGE_DEFAULT;
            s.CPUAccessFlags = 0;
            dev->CreateTexture2D(&s, NULL, &g_gdiResolved);
        }
        s.Usage = D3D11_USAGE_STAGING;
        s.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        dev->CreateTexture2D(&s, NULL, &g_gdiStaging);
        if (!bgra)
            g_gdiPixels = (unsigned char *)malloc((size_t)d.Width * d.Height * 4);
    }
    D3D11_MAPPED_SUBRESOURCE m;
    if ((rgba || bgra || ten) && g_gdiStaging)
    {
        ID3D11Texture2D *src = bb;
        if (g_gdiResolved)
        {
            ctx->ResolveSubresource(g_gdiResolved, 0, bb, 0, d.Format);
            src = g_gdiResolved;
        }
        ctx->CopyResource(g_gdiStaging, src);
        if (SUCCEEDED(ctx->Map(g_gdiStaging, 0, D3D11_MAP_READ, 0, &m)))
        {
            int pitch;
            const void *pixels = to_bgrx(m.pData, m.RowPitch, d.Width, d.Height, rgba, ten, &pitch);
            if (pixels)
                wl_display_gdi_draw(pixels, pitch, (int)d.Width, (int)d.Height, 32, 0);
            ctx->Unmap(g_gdiStaging, 0);
        }
    }
    ctx->Release();
    dev->Release();
    bb->Release();
}

// The frame out: by GDI into the window, the swap chain presenting into its hidden child at no
// pace of its own (one composition of the screen per interval asked), or the game's Present.
// The settings menu presents through it too.
#ifndef DXGI_PRESENT_ALLOW_TEARING
#define DXGI_PRESENT_ALLOW_TEARING 0x00000200UL // dxgi1_5.h
#endif

static HRESULT(STDMETHODCALLTYPE *oPresent)(IDXGISwapChain *, UINT, UINT);
static HRESULT STDMETHODCALLTYPE present_out(IDXGISwapChain *sc, UINT sync, UINT flags)
{
    // [Display] VSYNC: the wait the game asks (logged when it changes, the first 10 times), or
    // always one refresh (its tearing flag dropped: DXGI wants it with an interval of 0 only), or none
    static UINT lastSync = 0xFFFFFFFF, lastFlags;
    static int told;
    if ((sync != lastSync || (flags & ~DXGI_PRESENT_TEST) != lastFlags) && told < 10)
    {
        told++;
        wl_log("DXGI Present: the game's sync interval %u, flags 0x%x (VSYNC %s)", sync, flags,
               wl_display_vsync() == WL_VSYNC_ON ? "ON" : wl_display_vsync() == WL_VSYNC_OFF ? "OFF" : "GAME");
    }
    lastSync = sync;
    lastFlags = flags & ~DXGI_PRESENT_TEST;
    int vsync = wl_display_vsync();
    if (vsync == WL_VSYNC_ON && sync == 0)
    {
        sync = 1;
        flags &= ~(UINT)DXGI_PRESENT_ALLOW_TEARING;
    }
    else if (vsync == WL_VSYNC_OFF)
        sync = 0;
    if (!wl_display_gdi() || (flags & DXGI_PRESENT_TEST))
        return oPresent(sc, sync, flags);
    if (wl_display_gdi_due(!sync)) // a game that does not wait for the screen: not slowed down by the copy
        gdi_copy(sc);
    HRESULT hr = oPresent(sc, 0, flags);
    for (UINT i = 0; i < sync; i++)
        DwmFlush();
    return hr == DXGI_STATUS_OCCLUDED ? S_OK : hr; // its child is hidden: the game keeps drawing
}

static HRESULT STDMETHODCALLTYPE hPresent(IDXGISwapChain *sc, UINT sync, UINT flags)
{
    static unsigned frames, lastFrames;
    static ULONGLONG lastTick;
    static LONGLONG lastPresent;
    const LONGLONG menuStart = qpc_now();
    InterlockedExchange(&g_inMenu, 1);
    if (is_d3d10(sc))
        wl_menu_present10(sc, present_out); // Tab: the menu runs here until it is closed
    else
        wl_menu_present11(sc, present_out);
    // The time the menu was open is not the frame's
    const LONGLONG menuTicks = qpc_now() - menuStart;
    if (lastPresent)
    {
        lastPresent += menuTicks;
        InterlockedExchangeAdd64(&g_lastPresentTick, menuTicks);
    }
    InterlockedExchange(&g_inMenu, 0);
    wl_d3d11_take_pending_shot(sc);
    const LONGLONG destStart = qpc_now();
    wl_display_dest(); // F11, Alt+Enter, the mode chosen in the menu
    const LONGLONG presentStart = qpc_now();
    static double ownMs, ownLongest; // windowsloader's own part, in the 10 s
    static unsigned ownSlow;
    if (frame_stats())
    {
        const double ms = qpc_ms(presentStart - destStart);
        ownMs += ms;
        ownSlow += ms > 10;
        if (ms > ownLongest)
            ownLongest = ms;
    }
    InterlockedExchange(&g_inPresent, 1);
    HRESULT hr = present_out(sc, sync, flags);
    InterlockedExchange(&g_inPresent, 0);
    const double presentMs = qpc_ms(qpc_now() - presentStart);
    wl_frame_presented();

    // Occluded (the window hidden or the screen locked): DXGI draws nothing until it is shown again
    static HRESULT lastHr = S_OK;
    if (hr != lastHr && frames)
    {
        wl_log("DXGI Present -> 0x%08lx%s", hr, hr == DXGI_STATUS_OCCLUDED ? " (occluded)" : hr == S_OK ? " (drawing again)" : "");
        lastHr = hr;
    }
    ULONGLONG now = GetTickCount64();
    // A freeze of a few hundred ms is lost in the 10 s mean: the frames over 100 ms, each when it
    // happens (at most 20 a period, a loading screen makes many), and the longest of the period
    static double longest;
    static unsigned hitches, logged;
    const LONGLONG pc = qpc_now();
    const double frameMs = lastPresent ? qpc_ms(pc - lastPresent) : 0;
    const int slow = frameMs > 100 && ++hitches <= 20 && logged < 2000; // a game kept slow for hours: the log bounded
    logged += slow;
    if (slow && logged == 2000)
        wl_log("DXGI Present: 2000 frames over 100 ms written, the next ones are only counted");
    if (frameMs > longest)
        longest = frameMs;
    if (slow)
        wl_log("DXGI Present: frame %u took %.0f ms", frames, frameMs);
    if (frame_stats())
    {
        // Since the frame before: what the game waited for, or did meanwhile on its other threads
        const LONG shaders = InterlockedExchange(&g_shaderCount, 0), gcs = InterlockedExchange(&g_gcCount, 0);
        const double shaderMs = qpc_ms(InterlockedExchange64(&g_shaderTicks, 0)), gcMs = qpc_ms(InterlockedExchange64(&g_gcTicks, 0));
        const Spent s = spent_since_last();
        if (slow)
        {
            wl_log("frame time:   window work %.0f ms, Present %.0f ms, process CPU %.0f ms, page faults %u, read %llu KB; shaders made %ld, %.0f ms; garbage collection "
                   "pauses %ld, %.0f ms",
                   qpc_ms(presentStart - destStart), presentMs, s.cpuMs, s.faults, s.readKB, shaders, shaderMs, gcs, gcMs);
            log_video_memory(sc);
        }
    }
    lastPresent = pc;
    InterlockedExchange64(&g_lastPresentTick, qpc_now());
    InterlockedIncrement(&g_framesDone);
    if (frame_stats())
    {
        InterlockedExchange(&g_presentThread, (LONG)GetCurrentThreadId());
        HANDLE watch = frames ? NULL : CreateThread(NULL, 0, slow_frame_watch, NULL, 0, NULL);
        if (watch)
            CloseHandle(watch);
    }
    if (!frames++)
    {
        lastTick = now;
        DXGI_SWAP_CHAIN_DESC d;
        if (SUCCEEDED(sc->GetDesc(&d)))
            wl_frame_size((int)d.BufferDesc.Width, (int)d.BufferDesc.Height);
        wl_log("DXGI Present: first frame (hr=0x%08lx)", hr);
    }
    // Where DXGI shows the buffers: their size against the window's (stretched between the two)
    if (frames == 1 || frames == 600)
    {
        DXGI_SWAP_CHAIN_DESC d;
        RECT c, w;
        if (SUCCEEDED(sc->GetDesc(&d)) && GetClientRect(d.OutputWindow, &c) && GetWindowRect(d.OutputWindow, &w))
            wl_log("DXGI Present: buffers %ux%u (swap %d, scaling %d, flags 0x%x) shown in window %p, client %ldx%ld, on the screen %ld,%ld-%ld,%ld%s",
                   d.BufferDesc.Width, d.BufferDesc.Height, (int)d.SwapEffect, (int)d.BufferDesc.Scaling, d.Flags, d.OutputWindow, c.right,
                   c.bottom, w.left, w.top, w.right, w.bottom, IsWindowVisible(d.OutputWindow) ? "" : " (hidden)");
    }
    else if (now - lastTick >= 10000)
    {
        if (frame_stats())
        {
            watch_mono_gc();
            log_video_memory(sc);
            wl_log("frame time: windowsloader's window work before Present: %.0f ms in all, longest %.0f ms, %u over 10 ms", ownMs, ownLongest, ownSlow);
            ownMs = ownLongest = 0;
            ownSlow = 0;
        }
        // A 32-bit game short of address space fails its allocations: what holds it, by kind
        unsigned long long kinds[3] = {0, 0, 0}, largestFree = 0;
        MEMORY_BASIC_INFORMATION mbi;
        for (const char *p = NULL; VirtualQuery(p, &mbi, sizeof mbi) == sizeof mbi; p = (const char *)mbi.BaseAddress + mbi.RegionSize)
        {
            if (mbi.State == MEM_FREE && mbi.RegionSize > largestFree)
                largestFree = mbi.RegionSize;
            else if (mbi.State != MEM_FREE)
                kinds[mbi.Type == MEM_IMAGE ? 0 : mbi.Type == MEM_MAPPED ? 1 : 2] += mbi.RegionSize;
            if ((const char *)mbi.BaseAddress + mbi.RegionSize < (const char *)mbi.BaseAddress)
                break;
        }
        wl_log("DXGI Present: %u frames, %.1f fps, longest %.0f ms, %u over 100 ms; address space: images %llu MB, mapped %llu MB, private %llu MB, largest free %llu MB",
               frames, (frames - lastFrames) * 1000.0 / (double)(now - lastTick), longest, hitches, kinds[0] >> 20, kinds[1] >> 20, kinds[2] >> 20,
               largestFree >> 20);
        longest = 0;
        hitches = 0;
        wl_log("  resources: default %ld (%lld MB), immutable %ld (%lld MB), dynamic %ld (%lld MB), staging %ld (%lld MB)", g_resCount[0],
               g_resBytes[0] >> 20, g_resCount[1], g_resBytes[1] >> 20, g_resCount[2], g_resBytes[2] >> 20, g_resCount[3], g_resBytes[3] >> 20);
        lastFrames = frames;
        lastTick = now;
    }
    return hr;
}

static HRESULT(STDMETHODCALLTYPE *oSetFullscreenState)(IDXGISwapChain *, BOOL, IDXGIOutput *);
static HRESULT STDMETHODCALLTYPE hSetFullscreenState(IDXGISwapChain *sc, BOOL full, IDXGIOutput *out)
{
    if (full && g_wl.windowed)
    {
        static volatile LONG logged;
        if (InterlockedIncrement(&logged) <= 8)
            wl_log("DXGI SetFullscreenState(TRUE) refused (windowed mode)");
        HWND wnd = wl_display_hwnd();
        if (wnd && IsIconic(wnd))
        {
            ShowWindowAsync(wnd, SW_RESTORE);
            wl_display_set(wl_display_aspect(), wl_display_mode());
        }
        return S_OK;
    }
    return oSetFullscreenState(sc, full, out);
}

// ResizeBuffers(0, 0): the window's size. With the picture shown in windowsloader's child window,
// that is the child's (the picture's place on the screen), not the game's resolution: the game
// would go on drawing its own size in a corner of the larger buffer (Batman: 1360x768 in 1920x813).
// The buffers keep their size: DXGI stretches them into the child
static HRESULT(STDMETHODCALLTYPE *oResizeBuffers)(IDXGISwapChain *, UINT, UINT, UINT, DXGI_FORMAT, UINT);
static HRESULT STDMETHODCALLTYPE hResizeBuffers(IDXGISwapChain *sc, UINT count, UINT w, UINT h, DXGI_FORMAT format, UINT flags)
{
    DXGI_SWAP_CHAIN_DESC d;
    static int calls;
    if (calls++ < 8)
        wl_log("DXGI ResizeBuffers(%u, %ux%u, format %d, flags 0x%x)", count, w, h, (int)format, flags);
    if ((!w || !h) && wl_display_dxgi_shown() && SUCCEEDED(sc->GetDesc(&d)))
    {
        static int logged;
        if (!logged++)
            wl_log("  the window's size asked: the buffers kept at %ux%u (the picture stretched into its place)", d.BufferDesc.Width,
                   d.BufferDesc.Height);
        if (!w)
            w = d.BufferDesc.Width;
        if (!h)
            h = d.BufferDesc.Height;
    }
    return oResizeBuffers(sc, count, w, h, format, flags);
}

static void hook_swapchain(IDXGISwapChain *sc)
{
    static int done;
    if (done || !sc)
        return;
    done = 1;
    void **vt = vtable_of(sc);
    wl_hook_code(vt[SLOT_SWAPCHAIN_PRESENT], (void *)hPresent, (void **)&oPresent, "IDXGISwapChain::Present");
    wl_hook_code(vt[SLOT_SWAPCHAIN_SETFULLSCREENSTATE], (void *)hSetFullscreenState, (void **)&oSetFullscreenState, "IDXGISwapChain::SetFullscreenState");
    wl_hook_code(vt[SLOT_SWAPCHAIN_RESIZEBUFFERS], (void *)hResizeBuffers, (void **)&oResizeBuffers, "IDXGISwapChain::ResizeBuffers");
}

// A full-screen swap chain asked for: a windowed one instead
static const DXGI_SWAP_CHAIN_DESC *windowed_desc(const DXGI_SWAP_CHAIN_DESC *d, DXGI_SWAP_CHAIN_DESC *copy)
{
    if (!d || d->Windowed || !g_wl.windowed)
        return d;
    *copy = *d;
    copy->Windowed = TRUE;
    copy->BufferDesc.RefreshRate.Numerator = 0;
    copy->BufferDesc.RefreshRate.Denominator = 0;
    wl_log("  kept in a window");
    return copy;
}

// ------------------------------------------------------------------------------
// IDXGIFactory
// ------------------------------------------------------------------------------

// In a window, DXGI's own Alt+Enter would take the exclusive full screen
static HRESULT(STDMETHODCALLTYPE *oMakeWindowAssociation)(IDXGIFactory *, HWND, UINT);
static HRESULT STDMETHODCALLTYPE hMakeWindowAssociation(IDXGIFactory *f, HWND wnd, UINT flags)
{
    if (!wl_busy() && g_wl.windowed && !(flags & DXGI_MWA_NO_ALT_ENTER))
    {
        wl_log("IDXGIFactory::MakeWindowAssociation(%p, 0x%x): Alt+Enter left to windowsloader", wnd, flags);
        flags |= DXGI_MWA_NO_ALT_ENTER;
    }
    return oMakeWindowAssociation(f, wnd, flags);
}

static HRESULT(STDMETHODCALLTYPE *oCreateSwapChain)(IDXGIFactory *, IUnknown *, DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **);
static HRESULT STDMETHODCALLTYPE hCreateSwapChain(IDXGIFactory *f, IUnknown *dev, DXGI_SWAP_CHAIN_DESC *d, IDXGISwapChain **out)
{
    if (wl_busy())
        return oCreateSwapChain(f, dev, d, out);
    char where[128];
    wl_log("IDXGIFactory::CreateSwapChain [%s]", wl_where(WL_CALLER, where, sizeof where));
    log_desc("  asked", d);
    DXGI_SWAP_CHAIN_DESC copy, placed;
    const DXGI_SWAP_CHAIN_DESC *use = windowed_desc(d, &copy);
    if (use && g_wl.windowed)
    {
        placed = *use;
        placed.OutputWindow = wl_display_child(use->OutputWindow);
        use = &placed;
    }
    wl_busy_enter();
    HRESULT hr = oCreateSwapChain(f, dev, (DXGI_SWAP_CHAIN_DESC *)use, out);
    wl_busy_leave();
    wl_log("CreateSwapChain -> 0x%08lx", hr);
    if (SUCCEEDED(hr) && out)
    {
        hook_swapchain(*out);
        if (d && g_wl.windowed)
        {
            f->MakeWindowAssociation(d->OutputWindow, DXGI_MWA_NO_ALT_ENTER);
            wl_display_window(d->OutputWindow, (int)d->BufferDesc.Width, (int)d->BufferDesc.Height);
        }
    }
    return hr;
}

static HRESULT(STDMETHODCALLTYPE *oCreateSwapChainForHwnd)(IDXGIFactory2 *, IUnknown *, HWND, const DXGI_SWAP_CHAIN_DESC1 *,
                                                           const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *, IDXGIOutput *, IDXGISwapChain1 **);
static HRESULT STDMETHODCALLTYPE hCreateSwapChainForHwnd(IDXGIFactory2 *f, IUnknown *dev, HWND wnd, const DXGI_SWAP_CHAIN_DESC1 *d,
                                                         const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *fs, IDXGIOutput *out, IDXGISwapChain1 **sc)
{
    if (wl_busy())
        return oCreateSwapChainForHwnd(f, dev, wnd, d, fs, out, sc);
    char where[128];
    wl_log("IDXGIFactory2::CreateSwapChainForHwnd window=%p [%s]", wnd, wl_where(WL_CALLER, where, sizeof where));
    if (d)
        wl_log("  asked: %ux%u format=%d buffers=%u msaa=%u/%u swap=%d scaling=%d flags=0x%x windowed=%d", d->Width, d->Height, d->Format,
               d->BufferCount, d->SampleDesc.Count, d->SampleDesc.Quality, d->SwapEffect, d->Scaling, d->Flags, fs ? fs->Windowed : 1);
    DXGI_SWAP_CHAIN_FULLSCREEN_DESC copy;
    if (fs && !fs->Windowed && g_wl.windowed)
    {
        copy = *fs;
        copy.Windowed = TRUE;
        fs = &copy;
        wl_log("  kept in a window");
    }
    HWND target = g_wl.windowed ? wl_display_child(wnd) : wnd;
    wl_busy_enter();
    HRESULT hr = oCreateSwapChainForHwnd(f, dev, target, d, fs, out, sc);
    wl_busy_leave();
    wl_log("CreateSwapChainForHwnd -> 0x%08lx", hr);
    if (SUCCEEDED(hr) && sc)
    {
        hook_swapchain(*sc);
        if (g_wl.windowed)
        {
            f->MakeWindowAssociation(wnd, DXGI_MWA_NO_ALT_ENTER);
            if (d)
                wl_display_window(wnd, (int)d->Width, (int)d->Height);
        }
    }
    return hr;
}

static void hook_factory(IDXGIFactory *f)
{
    static int done, done2;
    if (!f)
        return;
    wl_vscreen_dxgi(f); // its output and its modes, when the game is told another screen
    if (!done)
    {
        done = 1;
        void **vt = vtable_of(f);
        wl_hook_code(vt[SLOT_FACTORY_CREATESWAPCHAIN], (void *)hCreateSwapChain, (void **)&oCreateSwapChain, "IDXGIFactory::CreateSwapChain");
        wl_hook_code(vt[SLOT_FACTORY_MAKEWINDOWASSOCIATION], (void *)hMakeWindowAssociation, (void **)&oMakeWindowAssociation,
                     "IDXGIFactory::MakeWindowAssociation");
    }
    IDXGIFactory2 *f2 = NULL;
    if (!done2 && SUCCEEDED(f->QueryInterface(__uuidof(IDXGIFactory2), (void **)&f2)) && f2)
    {
        done2 = 1;
        wl_hook_code(vtable_of(f2)[SLOT_FACTORY2_CREATESWAPCHAINFORHWND], (void *)hCreateSwapChainForHwnd, (void **)&oCreateSwapChainForHwnd,
                     "IDXGIFactory2::CreateSwapChainForHwnd");
        f2->Release();
    }
}

// The factory of the adapter the device was created on, the one a game reaches through
// IDXGIDevice::GetAdapter and IDXGIAdapter::GetParent
static void hook_factory_of(ID3D11Device *dev)
{
    hook_device(dev);
    IDXGIDevice *dx = NULL;
    IDXGIAdapter *ad = NULL;
    IDXGIFactory *f = NULL;
    wl_busy_enter();
    if (dev && SUCCEEDED(dev->QueryInterface(__uuidof(IDXGIDevice), (void **)&dx)) && SUCCEEDED(dx->GetAdapter(&ad)) &&
        SUCCEEDED(ad->GetParent(__uuidof(IDXGIFactory), (void **)&f)))
        hook_factory(f);
    if (f)
        f->Release();
    if (ad)
        ad->Release();
    if (dx)
        dx->Release();
    wl_busy_leave();
}

static HRESULT(WINAPI *oCreateDXGIFactory)(REFIID, void **);
static HRESULT WINAPI hCreateDXGIFactory(REFIID iid, void **out)
{
    wl_busy_enter();
    HRESULT hr = oCreateDXGIFactory(iid, out);
    wl_busy_leave();
    if (SUCCEEDED(hr) && out && !wl_is_system_caller(WL_CALLER))
        hook_factory((IDXGIFactory *)*out);
    return hr;
}

static HRESULT(WINAPI *oCreateDXGIFactory1)(REFIID, void **);
static HRESULT WINAPI hCreateDXGIFactory1(REFIID iid, void **out)
{
    wl_busy_enter();
    HRESULT hr = oCreateDXGIFactory1(iid, out);
    wl_busy_leave();
    if (SUCCEEDED(hr) && out && !wl_is_system_caller(WL_CALLER))
        hook_factory((IDXGIFactory *)*out);
    return hr;
}

// ------------------------------------------------------------------------------
// d3d11.dll
// ------------------------------------------------------------------------------

// The adapter showing the screen, for a dedicated GPU without outputs of its own (a laptop's,
// whose screen is the integrated GPU's): the game enumerates its adapter's outputs and takes the
// first one without checking (Daytona Championship USA)
static IDXGIAdapter *g_displayAdapter;

static HRESULT(STDMETHODCALLTYPE *oEnumOutputs)(IDXGIAdapter *, UINT, IDXGIOutput **);
static HRESULT STDMETHODCALLTYPE hEnumOutputs(IDXGIAdapter *ad, UINT index, IDXGIOutput **out)
{
    HRESULT hr = oEnumOutputs(ad, index, out);
    if (hr != DXGI_ERROR_NOT_FOUND || !g_displayAdapter || ad == g_displayAdapter || wl_busy() || wl_is_system_caller(WL_CALLER))
        return hr;
    IDXGIOutput *own = NULL;
    if (index && SUCCEEDED(oEnumOutputs(ad, 0, &own)))
    {
        own->Release(); // it has outputs of its own: the list simply ends here
        return hr;
    }
    hr = oEnumOutputs(g_displayAdapter, index, out);
    static int logged;
    if (!logged++)
        wl_log(SUCCEEDED(hr) ? "IDXGIAdapter::EnumOutputs: the adapter has no screen, the game gets the screens of the one showing them"
               : index ? "IDXGIAdapter::EnumOutputs: no more screens"
                       : "IDXGIAdapter::EnumOutputs: no screen on any adapter (screen off, or the session shown nowhere): the game "
                         "takes the first one without checking and stops");
    return hr;
}

// On a PC with two GPUs (a laptop's integrated and dedicated ones), Direct3D's default adapter is
// the integrated one, whose textures live in system memory mapped into the process: a 32-bit game
// with 2.4 GB of textures runs out of address space there (Daytona Championship USA at its car
// select). An arcade PC has one dedicated GPU: the game gets the adapter with the most dedicated
// video memory when it asks for the default one. WINDOWSLOADER_GPU=default keeps Windows' choice.
static IDXGIAdapter *best_adapter(void)
{
    wchar_t v[16] = L"";
    GetEnvironmentVariableW(L"WINDOWSLOADER_GPU", v, 16);
    if (!_wcsicmp(v, L"default"))
        return NULL;
    IDXGIFactory1 *f = NULL;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void **)&f)))
        return NULL;
    IDXGIAdapter1 *best = NULL, *ad = NULL;
    SIZE_T bestMemory = 0;
    UINT bestIndex = 0;
    for (UINT i = 0; f->EnumAdapters1(i, &ad) != DXGI_ERROR_NOT_FOUND; i++)
    {
        DXGI_ADAPTER_DESC1 d;
        if (SUCCEEDED(ad->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && d.DedicatedVideoMemory > bestMemory)
        {
            if (best)
                best->Release();
            best = ad;
            bestMemory = d.DedicatedVideoMemory;
            bestIndex = i;
        }
        else
            ad->Release();
    }
    // The first adapter is already the default one
    if (best && !bestIndex)
    {
        best->Release();
        best = NULL;
    }
    if (best)
    {
        // The screens stay the default adapter's
        IDXGIAdapter1 *first = NULL;
        if (!g_displayAdapter && SUCCEEDED(f->EnumAdapters1(0, &first)))
            g_displayAdapter = first;
        if (!oEnumOutputs)
            wl_hook_code(vtable_of(best)[SLOT_ADAPTER_ENUMOUTPUTS], (void *)hEnumOutputs, (void **)&oEnumOutputs, "IDXGIAdapter::EnumOutputs");
        DXGI_ADAPTER_DESC1 d;
        best->GetDesc1(&d);
        char name[128];
        WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof name, NULL, NULL);
        wl_log("  on %s (%llu MB of video memory) rather than Windows' default adapter", name, (unsigned long long)d.DedicatedVideoMemory >> 20);
    }
    f->Release();
    return best;
}

static HRESULT(WINAPI *oD3D11CreateDeviceAndSwapChain)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT,
                                                       const DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **, ID3D11Device **, D3D_FEATURE_LEVEL *,
                                                       ID3D11DeviceContext **);
static HRESULT WINAPI hD3D11CreateDeviceAndSwapChain(IDXGIAdapter *ad, D3D_DRIVER_TYPE type, HMODULE sw, UINT flags, const D3D_FEATURE_LEVEL *levels,
                                                     UINT nlevels, UINT sdk, const DXGI_SWAP_CHAIN_DESC *d, IDXGISwapChain **sc, ID3D11Device **dev,
                                                     D3D_FEATURE_LEVEL *level, ID3D11DeviceContext **ctx)
{
    // D3D11CreateDevice is this call without a swap chain
    if (wl_busy())
        return oD3D11CreateDeviceAndSwapChain(ad, type, sw, flags, levels, nlevels, sdk, d, sc, dev, level, ctx);
    char where[128];
    wl_log("D3D11CreateDeviceAndSwapChain type=%d flags=0x%x [%s]", type, flags, wl_where(WL_CALLER, where, sizeof where));
    DXGI_ADAPTER_DESC ad0;
    if (ad && SUCCEEDED(ad->GetDesc(&ad0)))
    {
        char name[128];
        WideCharToMultiByte(CP_UTF8, 0, ad0.Description, -1, name, sizeof name, NULL, NULL);
        wl_log("  on %s (%llu MB of video memory)", name, (unsigned long long)ad0.DedicatedVideoMemory >> 20);
    }
    log_desc("  asked", d);
    DXGI_SWAP_CHAIN_DESC copy, placed;
    const DXGI_SWAP_CHAIN_DESC *use = windowed_desc(d, &copy);
    if (use && sc && g_wl.windowed)
    {
        placed = *use;
        placed.OutputWindow = wl_display_child(use->OutputWindow);
        use = &placed;
    }
    IDXGIAdapter *best = !ad && type == D3D_DRIVER_TYPE_HARDWARE && !wl_is_system_caller(WL_CALLER) ? best_adapter() : NULL;
    wl_busy_enter();
    HRESULT hr = oD3D11CreateDeviceAndSwapChain(best ? best : ad, best ? D3D_DRIVER_TYPE_UNKNOWN : type, sw, flags, levels, nlevels, sdk,
                                                use, sc, dev, level, ctx);
    wl_busy_leave();
    if (best)
        best->Release();
    wl_log("D3D11CreateDeviceAndSwapChain -> 0x%08lx, feature level 0x%x", hr, level ? *level : 0);
    if (SUCCEEDED(hr) && sc)
        hook_swapchain(*sc);
    if (SUCCEEDED(hr) && sc && *sc && d && g_wl.windowed)
        wl_display_window(d->OutputWindow, (int)d->BufferDesc.Width, (int)d->BufferDesc.Height);
    if (SUCCEEDED(hr) && dev)
        hook_factory_of(*dev);
    return hr;
}

static HRESULT(WINAPI *oD3D11CreateDevice)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT, ID3D11Device **,
                                           D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
static HRESULT WINAPI hD3D11CreateDevice(IDXGIAdapter *ad, D3D_DRIVER_TYPE type, HMODULE sw, UINT flags, const D3D_FEATURE_LEVEL *levels, UINT nlevels,
                                         UINT sdk, ID3D11Device **dev, D3D_FEATURE_LEVEL *level, ID3D11DeviceContext **ctx)
{
    int nested = wl_busy();
    int game = !nested && !wl_is_system_caller(WL_CALLER);
    IDXGIAdapter *best = game && !ad && type == D3D_DRIVER_TYPE_HARDWARE ? best_adapter() : NULL;
    wl_busy_enter();
    HRESULT hr = oD3D11CreateDevice(best ? best : ad, best ? D3D_DRIVER_TYPE_UNKNOWN : type, sw, flags, levels, nlevels, sdk, dev, level, ctx);
    wl_busy_leave();
    if (best)
        best->Release();
    if (game)
    {
        char where[128];
        wl_log("D3D11CreateDevice type=%d flags=0x%x -> 0x%08lx, feature level 0x%x [%s]", type, flags, hr, level ? *level : 0,
               wl_where(WL_CALLER, where, sizeof where));
        if (SUCCEEDED(hr) && dev)
            hook_factory_of(*dev);
    }
    return hr;
}

// ------------------------------------------------------------------------------
// Smaller textures for a 32-bit Direct3D 10 game on a GPU without memory of its own, where they all
// take the game's address space: the large ones (compressed DDS with mip levels) are given to D3DX10
// without their largest level, a quarter of the size left (its own FirstMipLevel works them out again:
// the game's loadings would be twice as long). The menus' pictures (not compressed, without mip levels) stay
// whole, without the levels D3DX10 makes for them when it is not told, a third more: they are shown
// at their own size.
// Only where the game's module asks for it (wl_d3dx10_small_textures), the game giving no load
// information of its own: it must not read the size back from the texture.
// ------------------------------------------------------------------------------

// D3DX10_IMAGE_LOAD_INFO (the DirectX SDK's d3dx10tex.h), its default values
typedef struct
{
    UINT Width, Height, Depth, FirstMipLevel, MipLevels;
    D3D10_USAGE Usage;
    UINT BindFlags, CpuAccessFlags, MiscFlags;
    DXGI_FORMAT Format;
    UINT Filter, MipFilter;
    void *pSrcInfo;
} ImageLoadInfo;
#define LOAD_DEFAULT 0xFFFFFFFFu
static ImageLoadInfo g_oneLevelLoad = {LOAD_DEFAULT, LOAD_DEFAULT, LOAD_DEFAULT, LOAD_DEFAULT, 1, (D3D10_USAGE)LOAD_DEFAULT, LOAD_DEFAULT,
                                       LOAD_DEFAULT, LOAD_DEFAULT, (DXGI_FORMAT)-3, LOAD_DEFAULT, LOAD_DEFAULT, NULL};

enum
{
    SMALLER_FROM = 1024, // pixels, the longer side
    ONE_LEVEL_FROM = 256,
    OWN_MEMORY_MB = 768, // an adapter with less video memory keeps its textures in the PC's
    DDS_HEADER = 128,
};
static int g_smallTextures; // WL_TEXTURES_*
static int g_points;        // wl_d3d10_points_fix

// Mario Kart Arcade GP DX draws its 2D pictures (menus, texts, the race's displays) as lines with
// adjacency, four vertices each, through a geometry shader which takes one point and makes the
// rectangle from it: Direct3D leaves that undefined. NVIDIA runs the shader once, on the first vertex;
// a recent Intel GPU draws nothing (black menus). Those draws are given as that one point. The kind of
// primitive a geometry shader takes is read in its code as it is created, kept with the shader.
enum
{
    SLOT_DEVICE10_DRAWINSTANCED = 15,
    SLOT_DEVICE10_CREATEGEOMETRYSHADER = 80,
    SHADER_INPUT_PRIMITIVE = 0x5D, // dcl_inputPrimitive, the primitive in bits 11 to 16 (1: a point)
    SHADER_CUSTOM_DATA = 0x35,     // an instruction with its length in the next DWORD
};
// {6B1D7C52-3E0B-4F0E-9A55-0D1E6A7F2C31}
static const GUID g_pointShader = {0x6b1d7c52, 0x3e0b, 0x4f0e, {0x9a, 0x55, 0x0d, 0x1e, 0x6a, 0x7f, 0x2c, 0x31}};

static int shader_takes_points(const void *code, SIZE_T size)
{
    const unsigned char *c = (const unsigned char *)code;
    const DWORD *h = (const DWORD *)code; // "DXBC", hash, 1, size, chunks, their offsets
    if (!c || size < 32 || memcmp(c, "DXBC", 4) || h[7] > (size - 32) / 4)
        return 0;
    for (DWORD i = 0; i < h[7]; i++)
    {
        DWORD at = h[8 + i];
        if (at % 4 || at > size - 16 || memcmp(c + at, "SHDR", 4) && memcmp(c + at, "SHEX", 4))
            continue;
        const DWORD *t = (const DWORD *)(c + at + 8); // version, length in DWORDs, instructions
        SIZE_T n = (size - at - 8) / 4;
        if (t[1] < n)
            n = t[1];
        for (SIZE_T k = 2; k < n;)
        {
            DWORD op = t[k] & 0x7FF, len = op == SHADER_CUSTOM_DATA ? (k + 1 < n ? t[k + 1] : 0) : t[k] >> 24 & 0x7F;
            if (op == SHADER_INPUT_PRIMITIVE)
                return (t[k] >> 11 & 0x3F) == 1;
            if (!len)
                break;
            k += len;
        }
    }
    return 0;
}

static HRESULT(STDMETHODCALLTYPE *oCreateGeometryShader)(ID3D10Device *, const void *, SIZE_T, ID3D10GeometryShader **);
static HRESULT STDMETHODCALLTYPE hCreateGeometryShader(ID3D10Device *dev, const void *code, SIZE_T size, ID3D10GeometryShader **out)
{
    HRESULT hr = oCreateGeometryShader(dev, code, size, out);
    if (SUCCEEDED(hr) && out && *out && shader_takes_points(code, size))
    {
        int yes = 1;
        (*out)->SetPrivateData(g_pointShader, sizeof yes, &yes);
    }
    return hr;
}

static void(STDMETHODCALLTYPE *oDrawInstanced)(ID3D10Device *, UINT, UINT, UINT, UINT);
static void STDMETHODCALLTYPE hDrawInstanced(ID3D10Device *dev, UINT vertices, UINT instances, UINT firstVertex, UINT firstInstance)
{
    D3D10_PRIMITIVE_TOPOLOGY topology = D3D10_PRIMITIVE_TOPOLOGY_UNDEFINED;
    int takesPoint = 0;
    if (vertices == 4)
        dev->IAGetPrimitiveTopology(&topology);
    if (topology == D3D10_PRIMITIVE_TOPOLOGY_LINELIST_ADJ)
    {
        ID3D10GeometryShader *gs = NULL;
        dev->GSGetShader(&gs);
        if (gs)
        {
            UINT size = sizeof takesPoint;
            if (FAILED(gs->GetPrivateData(g_pointShader, &size, &takesPoint)))
                takesPoint = 0;
            gs->Release();
        }
    }
    if (!takesPoint)
    {
        oDrawInstanced(dev, vertices, instances, firstVertex, firstInstance);
        return;
    }
    static int logged;
    if (!logged++)
        wl_log("Direct3D 10: the 2D pictures' lines with adjacency given as the points their geometry shader takes");
    dev->IASetPrimitiveTopology(D3D10_PRIMITIVE_TOPOLOGY_POINTLIST);
    oDrawInstanced(dev, 1, instances, firstVertex, firstInstance);
    dev->IASetPrimitiveTopology(topology);
}

// The game's device, seen in its first D3DX10 load: an effect, before its first shader
static void device10_seen(ID3D10Device *dev)
{
    static volatile LONG done;
    if (!dev || !g_points || InterlockedExchange(&done, 1))
        return;
    void **vt = vtable_of(dev);
    wl_hook_code(vt[SLOT_DEVICE10_CREATEGEOMETRYSHADER], (void *)hCreateGeometryShader, (void **)&oCreateGeometryShader,
                 "ID3D10Device::CreateGeometryShader");
    wl_hook_code(vt[SLOT_DEVICE10_DRAWINSTANCED], (void *)hDrawInstanced, (void **)&oDrawInstanced, "ID3D10Device::DrawInstanced");
}

static HRESULT(WINAPI *oD3DX10CreateEffectFromFileA)(const char *, const void *, void *, const char *, UINT, UINT, ID3D10Device *, void *, void *,
                                                     void **, ID3D10Blob **, HRESULT *);
static HRESULT WINAPI hD3DX10CreateEffectFromFileA(const char *file, const void *defines, void *include, const char *profile, UINT flags, UINT fxFlags,
                                                   ID3D10Device *dev, void *pool, void *pump, void **out, ID3D10Blob **errors, HRESULT *result)
{
    device10_seen(dev);
    return oD3DX10CreateEffectFromFileA(file, defines, include, profile, flags, fxFlags, dev, pool, pump, out, errors, result);
}

static HRESULT(WINAPI *oD3DX10CreateEffectFromFileW)(const wchar_t *, const void *, void *, const char *, UINT, UINT, ID3D10Device *, void *, void *,
                                                     void **, ID3D10Blob **, HRESULT *);
static HRESULT WINAPI hD3DX10CreateEffectFromFileW(const wchar_t *file, const void *defines, void *include, const char *profile, UINT flags,
                                                   UINT fxFlags, ID3D10Device *dev, void *pool, void *pump, void **out, ID3D10Blob **errors,
                                                   HRESULT *result)
{
    device10_seen(dev);
    return oD3DX10CreateEffectFromFileW(file, defines, include, profile, flags, fxFlags, dev, pool, pump, out, errors, result);
}

void wl_d3d10_points_fix(void)
{
    g_points = 1;
}

void wl_d3dx10_small_textures(int mode)
{
    g_smallTextures = mode;
}

static int device_wants_smaller(ID3D10Device *dev)
{
    static volatile LONG known; // 1 no, 2 yes
    if (g_smallTextures == WL_TEXTURES_SMALLER)
        return 1;
    if (g_smallTextures != WL_TEXTURES_AUTO || !dev)
        return 0;
    if (!known)
    {
        IDXGIDevice *dxgi = NULL;
        IDXGIAdapter *ad = NULL;
        DXGI_ADAPTER_DESC d;
        int smaller = 0;
        if (SUCCEEDED(dev->QueryInterface(__uuidof(IDXGIDevice), (void **)&dxgi)) && SUCCEEDED(dxgi->GetAdapter(&ad)) && SUCCEEDED(ad->GetDesc(&d)))
        {
            smaller = d.DedicatedVideoMemory >> 20 < OWN_MEMORY_MB;
            if (InterlockedExchange(&known, smaller ? 2 : 1) == 0)
                wl_log("textures: %llu MB of video memory, the large ones loaded %s", (unsigned long long)d.DedicatedVideoMemory >> 20,
                       smaller ? "without their largest level (they take the game's own memory)" : "whole");
        }
        if (ad)
            ad->Release();
        if (dxgi)
            dxgi->Release();
        return smaller;
    }
    return known == 2;
}

// What to do with a DDS picture, from its header: its largest level's bytes to leave out (a flat
// one, compressed, large, with other levels, the next one still whole blocks of 4x4 pixels), or one
// level only (it has no other and is not compressed, a menu's: the compressed ones are the 3D's, slower
// to draw far away without the levels D3DX10 makes)
static size_t largest_level(const unsigned char *h, size_t size, int *oneLevel)
{
    *oneLevel = 0;
    if (size < DDS_HEADER || memcmp(h, "DDS ", 4))
        return 0;
    const DWORD *f = (const DWORD *)h;
    DWORD height = f[3], width = f[4], mips = f[7], code = f[21], caps2 = f[28], longer = width > height ? width : height;
    if (caps2 || !width || !height || longer > 16384)
        return 0;
    if (mips <= 1 && !code)
        *oneLevel = longer >= ONE_LEVEL_FROM;
    int block = code == MAKEFOURCC('D', 'X', 'T', '1')                                                    ? 8
                : code == MAKEFOURCC('D', 'X', 'T', '3') || code == MAKEFOURCC('D', 'X', 'T', '5') ||
                          code == MAKEFOURCC('A', 'T', 'I', '2')                                          ? 16
                                                                                                          : 0;
    if (mips <= 2 || longer < SMALLER_FROM || width % 8 || height % 8 || !block)
        return 0;
    return (size_t)(width / 4) * (height / 4) * block;
}

// The header of the same picture without its largest level
static void smaller_header(unsigned char *h, size_t level)
{
    DWORD *f = (DWORD *)h;
    f[3] /= 2;
    f[4] /= 2;
    f[5] = (DWORD)(level / 4); // the new largest level's size
    f[7] -= 1;
}

static HRESULT(WINAPI *oD3DX10CreateShaderResourceViewFromMemory)(ID3D10Device *, const void *, SIZE_T, void *, void *, ID3D10ShaderResourceView **, HRESULT *);
// Loaded at once, whatever the game asked (its thread pump): the memory is only there for the call
static int load_smaller(ID3D10Device *dev, const unsigned char *dds, size_t size, ID3D10ShaderResourceView **out, HRESULT *result, HRESULT *hr)
{
    *hr = oD3DX10CreateShaderResourceViewFromMemory(dev, dds, size, NULL, NULL, out, NULL);
    if (FAILED(*hr))
        return 0;
    if (result)
        *result = *hr;
    return 1;
}

static HRESULT WINAPI hD3DX10CreateShaderResourceViewFromMemory(ID3D10Device *dev, const void *data, SIZE_T size, void *load, void *pump,
                                                                ID3D10ShaderResourceView **out, HRESULT *result)
{
    device10_seen(dev);
    int oneLevel = 0;
    size_t level = data && !load && device_wants_smaller(dev) ? largest_level((const unsigned char *)data, size, &oneLevel) : 0;
    if (level && DDS_HEADER + level < size)
    {
        unsigned char *copy = (unsigned char *)malloc(size - level);
        HRESULT hr;
        if (copy)
        {
            memcpy(copy, data, DDS_HEADER);
            memcpy(copy + DDS_HEADER, (const unsigned char *)data + DDS_HEADER + level, size - level - DDS_HEADER);
            smaller_header(copy, level);
            int done = load_smaller(dev, copy, size - level, out, result, &hr);
            free(copy);
            if (done)
                return hr;
        }
    }
    return oD3DX10CreateShaderResourceViewFromMemory(dev, data, size, oneLevel ? &g_oneLevelLoad : load, pump, out, result);
}

static HRESULT(WINAPI *oD3DX10CreateShaderResourceViewFromFileA)(ID3D10Device *, const char *, void *, void *, ID3D10ShaderResourceView **, HRESULT *);
static HRESULT WINAPI hD3DX10CreateShaderResourceViewFromFileA(ID3D10Device *dev, const char *file, void *load, void *pump,
                                                               ID3D10ShaderResourceView **out, HRESULT *result)
{
    device10_seen(dev);
    int oneLevel = 0, done = 0;
    HRESULT hr = S_OK;
    HANDLE f = file && !load && device_wants_smaller(dev) ? CreateFileA(file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL)
                                                          : INVALID_HANDLE_VALUE;
    if (f != INVALID_HANDLE_VALUE)
    {
        unsigned char h[DDS_HEADER];
        DWORD got = 0, size = GetFileSize(f, NULL);
        size_t level = ReadFile(f, h, sizeof h, &got, NULL) ? largest_level(h, got, &oneLevel) : 0;
        if (level && size != INVALID_FILE_SIZE && DDS_HEADER + level < size)
        {
            DWORD rest = (DWORD)(size - level - DDS_HEADER);
            unsigned char *dds = (unsigned char *)malloc(DDS_HEADER + rest);
            if (dds && SetFilePointer(f, (LONG)(DDS_HEADER + level), NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER &&
                ReadFile(f, dds + DDS_HEADER, rest, &got, NULL) && got == rest)
            {
                memcpy(dds, h, DDS_HEADER);
                smaller_header(dds, level);
                done = load_smaller(dev, dds, DDS_HEADER + rest, out, result, &hr);
            }
            free(dds);
        }
        CloseHandle(f);
    }
    return done ? hr : oD3DX10CreateShaderResourceViewFromFileA(dev, file, oneLevel ? &g_oneLevelLoad : load, pump, out, result);
}

static WlHook g_hooks[] = {
    WL_HOOK(L"d3dx10_43.dll", D3DX10CreateEffectFromFileA),
    WL_HOOK(L"d3dx10_43.dll", D3DX10CreateEffectFromFileW),
    WL_HOOK(L"d3dx10_43.dll", D3DX10CreateShaderResourceViewFromMemory),
    WL_HOOK(L"d3dx10_43.dll", D3DX10CreateShaderResourceViewFromFileA),
    WL_HOOK(L"d3d11.dll", D3D11CreateDeviceAndSwapChain),
    WL_HOOK(L"d3d11.dll", D3D11CreateDevice),
    WL_HOOK(L"dxgi.dll", CreateDXGIFactory),
    WL_HOOK(L"dxgi.dll", CreateDXGIFactory1),
};

void wl_d3d11_hooks(void)
{
    wl_hooks_add(g_hooks, sizeof g_hooks / sizeof g_hooks[0]);
}
