// windowsloader - runs Windows arcade games with emulated cabinet hardware
// Copyright (C) 2026 Benjamin Maurin - njz3
// License: GNU General Public License version 3 (GPL v3)
//
// This program is free software: you can redistribute it and/or modify it under the terms of
// the GNU General Public License version 3 as published by the Free Software Foundation.
// It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even
// the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the LICENSE
// file for the full text. The author reserves the right to change the license of this code.

// The DirectInput mouse given to a game when the PC has none (vdinput.h): a cabinet without a
// mouse fails CreateDevice(GUID_SysMouse) with DIERR_DEVICENOTREG, and a game that wants one stops
// (D1GP Arcade: "Could not set create the mouse device"). This one never moves and has no button
// pressed; its methods succeed.

#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <new>
#include <string.h>

#include "vdinput.h"

static void copy_name(char *out, size_t size, const char *in)
{
    strncpy_s(out, size, in, _TRUNCATE);
}
static void copy_name(WCHAR *out, size_t size, const char *in)
{
    MultiByteToWideChar(CP_ACP, 0, in, -1, out, (int)size);
    out[size - 1] = 0;
}

template <typename Base, typename ObjCb, typename ObjInst, typename DevInst, typename EffCb, typename EffInfo, typename Str, typename ActFmt,
          typename ImgHdr>
class NullMouse : public Base
{
    LONG m_refs = 1;
    const IID &m_iid;

  public:
    explicit NullMouse(const IID &iid) : m_iid(iid)
    {
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, LPVOID *out) override
    {
        if (!out)
            return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, m_iid))
        {
            *out = this;
            AddRef();
            return S_OK;
        }
        *out = NULL;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return (ULONG)InterlockedIncrement(&m_refs);
    }
    ULONG STDMETHODCALLTYPE Release() override
    {
        LONG n = InterlockedDecrement(&m_refs);
        if (!n)
            delete this;
        return (ULONG)n;
    }
    HRESULT STDMETHODCALLTYPE GetCapabilities(LPDIDEVCAPS caps) override
    {
        if (!caps || caps->dwSize < sizeof(DIDEVCAPS_DX3))
            return DIERR_INVALIDPARAM;
        DWORD size = caps->dwSize;
        memset(caps, 0, size);
        caps->dwSize = size;
        caps->dwFlags = DIDC_ATTACHED | DIDC_EMULATED;
        caps->dwDevType = DI8DEVTYPE_MOUSE | (DI8DEVTYPEMOUSE_UNKNOWN << 8);
        caps->dwAxes = 3;
        caps->dwButtons = 3;
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumObjects(ObjCb, LPVOID, DWORD) override
    {
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE GetProperty(REFGUID, LPDIPROPHEADER) override
    {
        return DIERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE SetProperty(REFGUID, LPCDIPROPHEADER) override
    {
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE Acquire() override
    {
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE Unacquire() override
    {
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDeviceState(DWORD size, LPVOID data) override
    {
        if (!data)
            return DIERR_INVALIDPARAM;
        memset(data, 0, size);
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDeviceData(DWORD, LPDIDEVICEOBJECTDATA, LPDWORD count, DWORD) override
    {
        if (count)
            *count = 0;
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE SetDataFormat(LPCDIDATAFORMAT format) override
    {
        return format ? DI_OK : DIERR_INVALIDPARAM;
    }
    HRESULT STDMETHODCALLTYPE SetEventNotification(HANDLE) override
    {
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE SetCooperativeLevel(HWND, DWORD) override
    {
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE GetObjectInfo(ObjInst *, DWORD, DWORD) override
    {
        return DIERR_OBJECTNOTFOUND;
    }
    HRESULT STDMETHODCALLTYPE GetDeviceInfo(DevInst *d) override
    {
        if (!d || d->dwSize < sizeof(DWORD) * 2)
            return DIERR_INVALIDPARAM;
        DWORD size = d->dwSize;
        memset(d, 0, size);
        d->dwSize = size;
        d->guidInstance = GUID_SysMouse;
        d->guidProduct = GUID_SysMouse;
        d->dwDevType = DI8DEVTYPE_MOUSE | (DI8DEVTYPEMOUSE_UNKNOWN << 8);
        copy_name(d->tszInstanceName, MAX_PATH, "Mouse");
        copy_name(d->tszProductName, MAX_PATH, "Mouse");
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE RunControlPanel(HWND, DWORD) override
    {
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE Initialize(HINSTANCE, DWORD, REFGUID) override
    {
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE CreateEffect(REFGUID, LPCDIEFFECT, LPDIRECTINPUTEFFECT *out, LPUNKNOWN) override
    {
        if (out)
            *out = NULL;
        return DIERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE EnumEffects(EffCb, LPVOID, DWORD) override
    {
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE GetEffectInfo(EffInfo *, REFGUID) override
    {
        return DIERR_DEVICENOTREG;
    }
    HRESULT STDMETHODCALLTYPE GetForceFeedbackState(LPDWORD) override
    {
        return DIERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE SendForceFeedbackCommand(DWORD) override
    {
        return DIERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE EnumCreatedEffectObjects(LPDIENUMCREATEDEFFECTOBJECTSCALLBACK, LPVOID, DWORD) override
    {
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE Escape(LPDIEFFESCAPE) override
    {
        return DIERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE Poll() override
    {
        return DI_NOEFFECT;
    }
    HRESULT STDMETHODCALLTYPE SendDeviceData(DWORD, LPCDIDEVICEOBJECTDATA, LPDWORD count, DWORD) override
    {
        if (count)
            *count = 0;
        return DI_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumEffectsInFile(Str, LPDIENUMEFFECTSINFILECALLBACK, LPVOID, DWORD) override
    {
        return DIERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE WriteEffectToFile(Str, DWORD, LPDIFILEEFFECT, DWORD) override
    {
        return DIERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE BuildActionMap(ActFmt *, Str, DWORD) override
    {
        return DIERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE SetActionMap(ActFmt *, Str, DWORD) override
    {
        return DIERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE GetImageInfo(ImgHdr *) override
    {
        return DIERR_UNSUPPORTED;
    }
};

typedef NullMouse<IDirectInputDevice8A, LPDIENUMDEVICEOBJECTSCALLBACKA, DIDEVICEOBJECTINSTANCEA, DIDEVICEINSTANCEA, LPDIENUMEFFECTSCALLBACKA,
                  DIEFFECTINFOA, LPCSTR, DIACTIONFORMATA, DIDEVICEIMAGEINFOHEADERA>
    NullMouseA;
typedef NullMouse<IDirectInputDevice8W, LPDIENUMDEVICEOBJECTSCALLBACKW, DIDEVICEOBJECTINSTANCEW, DIDEVICEINSTANCEW, LPDIENUMEFFECTSCALLBACKW,
                  DIEFFECTINFOW, LPCWSTR, DIACTIONFORMATW, DIDEVICEIMAGEINFOHEADERW>
    NullMouseW;

void *wl_vmouse_create(int unicode)
{
    if (unicode)
        return static_cast<IDirectInputDevice8W *>(new (std::nothrow) NullMouseW(IID_IDirectInputDevice8W));
    return static_cast<IDirectInputDevice8A *>(new (std::nothrow) NullMouseA(IID_IDirectInputDevice8A));
}
