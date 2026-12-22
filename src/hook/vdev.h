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

#pragma once

#include <windows.h>

// Emulated devices other than the HID board: the drivers of an arcade platform ("\\.\mxsram" on a
// Sega RingEdge) and serial ports (a JVS bus on "COM4"). CreateFile on the name gives the game a
// handle of windowsloader's (a real event, so that CloseHandle and waits stay valid); ReadFile, WriteFile and
// DeviceIoControl on it go to the device's functions, SetFilePointer moves its position. A serial
// port's settings are taken as they come (devices.cpp), its event mask kept for WaitCommEvent.
// Overlapped calls complete at once, or by a packet to the completion port the handle is tied to;
// a read with nothing to read yet (ReadFileEx, or on a completion port) and a WaitCommEvent waiting
// for a byte stay pending until the device has some.

struct WlVirtualDevice
{
    const char *name; // as the game gives it to CreateFile; "COM4" also matches "\\.\COM4"
    // Each may be NULL: the call then fails with ERROR_INVALID_FUNCTION. offset is the handle's
    // file position (or the OVERLAPPED's offset), moved by the bytes read or written.
    BOOL (*ioctl)(DWORD code, const void *in, DWORD inSize, void *out, DWORD outSize, DWORD *returned);
    BOOL (*read)(void *buffer, DWORD size, DWORD *read, LONGLONG offset);
    BOOL (*write)(const void *buffer, DWORD size, DWORD *written, LONGLONG offset);
    // Serial ports (NULL for the others): the modem lines (MS_CTS_ON...), the bytes waiting
    DWORD (*modemStatus)(void);
    DWORD (*waiting)(void);
    // 1: open once at a time, as a real port is (a second CreateFile fails with ERROR_ACCESS_DENIED), for
    // a game that looks for its boards on every port. 0: opened as often as asked
    int exclusive;
};

void wl_vdev_register(const WlVirtualDevice *device);
// A device the game finds by its interface class (SetupDi, devices.cpp) rather than by its name
void wl_vdev_interface(const GUID *cls, const char *path);

// For the hooks in files.cpp and devices.cpp
const WlVirtualDevice *wl_vdev_by_path(const char *path);
HANDLE wl_vdev_open(const WlVirtualDevice *device);
const WlVirtualDevice *wl_vdev_of(HANDLE h); // NULL when h is not an emulated device's
BOOL wl_vdev_read(HANDLE h, void *buffer, DWORD size, DWORD *read, OVERLAPPED *ov);
BOOL wl_vdev_write(HANDLE h, const void *buffer, DWORD size, DWORD *written, OVERLAPPED *ov);
BOOL wl_vdev_ioctl(HANDLE h, DWORD code, const void *in, DWORD inSize, void *out, DWORD outSize, DWORD *returned, OVERLAPPED *ov);
// A serial port's events: SetCommMask's mask, GetCommMask's, WaitCommEvent (EV_RXCHAR waited for)
BOOL wl_vdev_set_mask(HANDLE h, DWORD mask);
DWORD wl_vdev_mask(HANDLE h);
BOOL wl_vdev_wait_event(HANDLE h, DWORD *events, OVERLAPPED *ov);
void wl_vdev_forget(HANDLE h);
void wl_vdev_hooks(void); // SetFilePointer(Ex), GetCommTimeouts, ReadFileEx, CreateIoCompletionPort...

// Passthrough to a real board on one of the PC's serial ports (vdev.cpp: [Emulation] and [Paths],
// as linuxloader's): the PC's port ("\\.\COM7") the game's goes to, NULL when emulated
const char *wl_vdev_real_port(const char *path);
void wl_vdev_settings(void); // once the settings are read
void wl_vdev_label(const char *name, const char *label); // WL_N("Carte du moteur du volant"), for the menu (lang.h)
// For the menu: the game's serial ports, the PC's port chosen for each ("" emulated), written back
int wl_serial_count(void);
const char *wl_serial_name(int k);
const char *wl_serial_label(int k);
int wl_serial_is_jvs(int k);
char *wl_serial_edit(int k); // 32 bytes
const char *wl_serial_started(int k);
int wl_serial_save(const wchar_t *file);
