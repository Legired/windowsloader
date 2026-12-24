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

// Sega RingEdge and RingWide, the platforms of Initial D Arcade Stage 6 AA, 7 AAX and 8 Infinity
// (OpenGL), Sega Racing Classic (d1a.exe, Direct3D 9), K.O. Drive (M-DriveR_RingWide.exe,
// Direct3D 9), Sonic & Sega All-Stars Racing (game.exe, Direct3D 9) and Let's Go Safari
// (GameSampR_RingWide.exe), all x86. The game reaches the PC board through Sega's amLib, linked into it:
// - drivers: \\.\mxsram (battery-backed SRAM, read and written as a disk), \\.\mxsuperio (the
//   hardware monitor of the Super I/O chip), \\.\mxsmbus (SMBus: EEPROM, a PCA9535 port expander),
//   \\.\columba;
// - the JVS I/O board on COM4 (Initial D 6, Sega Racing Classic) or through the \\.\mxjvs driver (the
//   others), the drive board (the wheel's motor) on COM1;
// - the platform's services by PCP (pcp.cpp) on 127.0.0.1:40100 and up: keychip, storage, network.
// The SRAM's geometry is that of segatools (common/amex/sram.c, Unlicense).

#include <winsock2.h>
#include <windows.h>
#include <winioctl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "servoboard.h"
#include "settings.h"
#include "ffb.h"
#include "filecrc.h"
#include "game.h"
#include "hooks.h"
#include "inputs.h"
#include "jvs.h"
#include "lang.h"
#include "link.h"
#include "log.h"
#include "model2drive.h"
#include "nfcreader.h"
#include "vscreen.h"
#include "outputs.h"
#include "pcp.h"
#include "vdev.h"
#include "wlshared.h"

// What differs from one game to the other
struct RingGame
{
    const wchar_t *exes[3];
    const wchar_t *testMode; // the cabinet's test mode program
    const wchar_t *marker;   // a file beside, for generic names (the test mode: exes[0] when NULL)
    const char *name, *title;
    const char *gameid;        // the keychip's
    const wchar_t *table;      // the keychip's answers, from the game's folder
    const char *platform;      // "AAL" RingEdge, "AAM" RingWide
    const char *maker, *board; // the PC's, as the BIOS gives them
    WORD driverVersion;        // of the drivers' interface (not the SMBus's, always 1): 1 (RingWide's amLib, Initial D 6's and
                               // Sega Racing Classic's amSramInit: the low word, 0x100 refused), 0x100 (Initial D 7 and 8, unchecked)
    const char *jvsPort, *jvsPort2; // K.O. Drive: the game on \\.\mxjvs, its TestMode.exe on COM4
    WlInput *inputs;
    int inputCount;
    const int (*switches)[2]; // an input, its bit in player 1's two switch bytes
    int switchCount;
    int freeWheelTest; // the servoboard's power-on test wants the wheel to turn (servoboard.h)
    int linkUp;        // the network card's link: Sonic wants it (query_nic_status 0) to ask its address
    const char *saveDrive; // a drive of the cabinet's, the game's folder here (Sonic's Y:\ssr_save.bin)
    int freePlayOption;    // the option FREE_PLAY (eeprom_system); 2: only in a record the game wrote
};

static const RingGame *g_game;
static int g_inTestProgram; // the program running is g_game->testMode
static wchar_t g_dir[MAX_PATH];
static char g_linkAddress[40]; // linked, query_ip_address's answer: "ip_address=192.168.75.2"

// ------------------------------------------------------------------------------
// SRAM kept in a file beside the game (in the write folder when there is one).
// 512 KB is the size segatools reports. Initial D 8's compiled backup map puts
// amUserDataRecord_Backup at 0xA0000 and 0xA0200 (0x200 bytes each, descriptor
// at VA 0x125AE08). A 512 KB device makes amSramWrite reject that range (-10)
// and issuing a guest license fails as error 5102, so that game gets 1 MB.
// ------------------------------------------------------------------------------

#define SRAM_SIZE 0x80000

static DWORD g_sramSize = SRAM_SIZE;

static HANDLE g_sramFile = INVALID_HANDLE_VALUE;

static HANDLE sram_file(void)
{
    if (g_sramFile == INVALID_HANDLE_VALUE)
    {
        wchar_t path[MAX_PATH], buf[MAX_PATH * 2]; // the write folder's path past MAX_PATH: \\?\...
        swprintf(path, MAX_PATH, L"%swl_sram.bin", g_dir);
        const wchar_t *at = wl_files_write_path(path, buf, MAX_PATH * 2); // with --write-dir, the game's folder untouched
        wl_busy_enter();
        g_sramFile = CreateFileW(at, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
        if (g_sramFile != INVALID_HANDLE_VALUE)
        {
            LARGE_INTEGER size;
            if (GetFileSizeEx(g_sramFile, &size) && size.QuadPart < g_sramSize)
            {
                LARGE_INTEGER end;
                end.QuadPart = g_sramSize;
                SetFilePointerEx(g_sramFile, end, NULL, FILE_BEGIN);
                SetEndOfFile(g_sramFile);
            }
        }
        wl_busy_leave();
    }
    return g_sramFile;
}

static BOOL sram_io(void *buffer, DWORD size, DWORD *done, LONGLONG offset, int write)
{
    HANDLE f = sram_file();
    if (f == INVALID_HANDLE_VALUE || offset >= g_sramSize)
    {
        *done = 0;
        return f != INVALID_HANDLE_VALUE;
    }
    if (offset + size > g_sramSize)
        size = (DWORD)(g_sramSize - offset);
    OVERLAPPED ov;
    memset(&ov, 0, sizeof ov);
    ov.Offset = (DWORD)offset;
    wl_busy_enter();
    BOOL ok = write ? WriteFile(f, buffer, size, done, &ov) : ReadFile(f, buffer, size, done, &ov);
    wl_busy_leave();
    return ok;
}

static BOOL sram_read(void *buffer, DWORD size, DWORD *read, LONGLONG offset)
{
    return sram_io(buffer, size, read, offset, 0);
}

static BOOL sram_write(const void *buffer, DWORD size, DWORD *written, LONGLONG offset)
{
    return sram_io((void *)buffer, size, written, offset, 1);
}

static BOOL zero_ioctl(DWORD code, const void *in, DWORD inSize, void *out, DWORD outSize, DWORD *returned);

// The sector size, asked after the geometry by K.O. Drive's amSramInit (+0x7bb3ea)
#define MXSRAM_IOCTL_GET_SECTOR_SIZE 0x9C406004

// Its interface's version: 1 for the SRAM's driver in every game (Sega Racing Classic's
// amSramInit +0x265105 and Initial D 6's +0x7fda15 want 1 in the low word; the other drivers' is
// the game's driverVersion). With another one, Sega Racing Classic keeps its test menu's settings
// (GAME ASSIGNMENTS) only while it runs
#define MX_IOCTL_GET_ABI_VERSION 0x9C406000

static BOOL sram_ioctl(DWORD code, const void *in, DWORD inSize, void *out, DWORD outSize, DWORD *returned)
{
    if (code == MX_IOCTL_GET_ABI_VERSION && outSize >= 2)
    {
        memset(out, 0, outSize);
        *(WORD *)out = 1;
        *returned = outSize;
        return TRUE;
    }
    if (code == MXSRAM_IOCTL_GET_SECTOR_SIZE && outSize >= 4)
    {
        *(DWORD *)out = 4;
        *returned = 4;
        return TRUE;
    }
    if (code == IOCTL_DISK_GET_DRIVE_GEOMETRY && outSize >= sizeof(DISK_GEOMETRY))
    {
        DISK_GEOMETRY *g = (DISK_GEOMETRY *)out;
        memset(g, 0, sizeof *g);
        g->Cylinders.QuadPart = g_sramSize / 4;
        g->TracksPerCylinder = 1;
        g->SectorsPerTrack = 1;
        g->BytesPerSector = 4;
        *returned = sizeof *g;
        return TRUE;
    }
    return zero_ioctl(code, in, inSize, out, outSize, returned);
}

static const WlVirtualDevice g_sram = {"\\\\.\\mxsram", sram_ioctl, sram_read, sram_write, NULL, NULL};

// ------------------------------------------------------------------------------
// The other drivers, whose requests are not known: zeros
// ------------------------------------------------------------------------------

// Every request answered with zeros, but the version of the driver's interface, asked by amLib
// of each one: the game's driverVersion in the low word (K.O. Drive's amSramInit +0x7bb2f3 wants
// 1; the SRAM's: above)
static BOOL zero_ioctl(DWORD code, const void *in, DWORD inSize, void *out, DWORD outSize, DWORD *returned)
{
    if (code == MX_IOCTL_GET_ABI_VERSION && outSize >= 2)
    {
        memset(out, 0, outSize);
        *(WORD *)out = g_game->driverVersion;
        *returned = outSize;
        return TRUE;
    }
    if (out)
        memset(out, 0, outSize);
    *returned = outSize;
    return TRUE;
}

// The Super I/O chip, as amHmGetLPCChipId reads it (K.O. Drive +0x7a9b60), for chips 0 and 1:
// its LPC registers {chip, 0x0b, register, value}: the ID in 0x20 and 0x21, 0xA020 or 0xA23x (a
// Fintek); its hardware monitor {chip, register, value}: register 0x48, the monitor's SMBus
// address, 0x10 to 0x6f
#define MXSUPERIO_IOCTL_LPC_READ 0x9C402004
#define MXSUPERIO_IOCTL_HWMON_READ 0x9C40200C

static BOOL superio_ioctl(DWORD code, const void *in, DWORD inSize, void *out, DWORD outSize, DWORD *returned)
{
    const unsigned char *req = (const unsigned char *)in;
    unsigned char *r = (unsigned char *)out;
    if (code == MXSUPERIO_IOCTL_LPC_READ && inSize >= 4 && outSize >= 4)
    {
        unsigned char reg = req[2];
        memmove(r, req, 3);
        r[3] = reg == 0x20 ? 0xA0 : reg == 0x21 ? 0x20 : 0;
        *returned = 4;
        return TRUE;
    }
    if (code == MXSUPERIO_IOCTL_HWMON_READ && inSize >= 3 && outSize >= 3)
    {
        unsigned char reg = req[1];
        memmove(r, req, 2);
        r[2] = reg == 0x48 ? 0x2D : 0;
        *returned = 3;
        return TRUE;
    }
    return zero_ioctl(code, in, inSize, out, outSize, returned);
}

static const WlVirtualDevice g_superio = {"\\\\.\\mxsuperio", superio_ioctl, NULL, NULL, NULL, NULL};

// ------------------------------------------------------------------------------
// SMBus, as the RingWide's amLib uses it (K.O. Drive amEepromInit +0x7b1190, amDipsw +0x7a0a0d).
// A request: {status, protocol, address, command, length, 32 bytes}, 0x9C402004; with a 16-bit
// command, {status, protocol, address (16 bits), command (16 bits), length, 32 bytes}, 0x9C40200C.
// The driver sets the status, 0 when done. Protocols seen: 3 a probe, 4 write a byte, 5 read a
// byte (the DIP switches' PCA9535), 8 write and 9 read a block (the EEPROM, its 16-bit offset as
// the command). The EEPROM is kept in a file beside the game, the other devices' registers in
// memory.
// ------------------------------------------------------------------------------

#define MXSMBUS_IOCTL_GET_VERSION 0x9C406008
#define MXSMBUS_IOCTL_REQUEST 0x9C402004
#define MXSMBUS_IOCTL_REQUEST_EX 0x9C40200C
#define EEPROM_SIZE 0x10000

static HANDLE g_eepromFile = INVALID_HANDLE_VALUE;
static unsigned char g_smbusRegs[128][256];

// The PCA9535 port expander's inputs (amDipsw): port 0 the DIP switches, port 1 bits 2 and 3 the
// board's Test and Service push buttons (amDipswGetPushsw +0x7a1f54); all active low
#define PCA9535_ADDRESS 0x20

static unsigned char pca9535_input(int port); // with the inputs, below

// The system records (amSysData) start with a CRC32 of their other bytes and have a copy 0x200
// further. The first, AM_SYSDATA_STATIC, is written by the cabinet's system, not by the game: its
// byte 0x0C is the board's region (1 Japan, 2, 4 export, 8 China), its 16 bytes at 0x0F the board's
// serial. Sonic & Sega All-Stars Racing starts its credits (amCredit, +0x414ed0) only with a region
// among those (+0x414950), so a blank or broken one is written with the keychip's export region.
#define RECORD 0x20

static int record_read(HANDLE file, unsigned char *r, DWORD at)
{
    OVERLAPPED ov;
    memset(&ov, 0, sizeof ov);
    ov.Offset = at;
    DWORD done = 0;
    return ReadFile(file, r, RECORD, &done, &ov) && done == RECORD && *(const unsigned *)r == wl_crc32(r + 4, RECORD - 4);
}

static void record_write(HANDLE file, unsigned char *r, DWORD at)
{
    *(unsigned *)r = wl_crc32(r + 4, RECORD - 4);
    for (DWORD copy = at; copy <= at + 0x200; copy += 0x200)
    {
        OVERLAPPED ov;
        memset(&ov, 0, sizeof ov);
        ov.Offset = copy;
        DWORD done = 0;
        WriteFile(file, r, RECORD, &done, &ov);
    }
}

// AM_SYSDATA_CREDIT (0x20) as Sonic writes it in a blank EEPROM (coins); its byte 0x0A is the free
// play. Sonic's test menu has no coin settings (the cabinet's system menu has them): the option
// FREE_PLAY sets it.
static const unsigned char g_creditDefault[RECORD] = {0, 0, 0, 0, 0, 0, 0, 0, 0x00, 0x01, 0x00, 0x01, 0x01, 0x00, 0x01, 0x01,
                                                      0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00};

// Initial D 6 to 8's own settings record at 0x1000 (0x74 bytes, a CRC32 of its other bytes, its copy
// right after, its game id twice at +4): its test menu's shop battle settings, +0x2B the SEAT NUMBER,
// +0x32 and +0x37 the pair (2 and 1: pair A; 0 and 0 a cabinet alone, pair Z, which never looks for
// its twin seat). Linked (LINK), cabinets 1 and 2 are seats 1 and 2 of pair A, as an Initial D 8 set
// by hand in its test menu (a third cabinet keeps its own settings). Without LINK, pair A with seat 1
// or 2 (what LINK writes; one set by hand in the test menu looks the same) is a cabinet alone again
// (pair Z, seat 0, as the game writes it): without LINK, no twin seat can be reached. Written only once
// the game has written its record (its first start): linked, the pair is then the next start's
#define ID_SETTINGS 0x1000
#define ID_SETTINGS_SIZE 0x74

static void eeprom_pair(HANDLE file)
{
    int k = wl_link_count() > 0 ? wl_link_cabinet() : 0;
    if (k < 0 || k > 2 || strncmp(g_game->name, "initiald", 8))
        return;
    unsigned char r[ID_SETTINGS_SIZE];
    OVERLAPPED ov;
    memset(&ov, 0, sizeof ov);
    ov.Offset = ID_SETTINGS;
    DWORD done = 0;
    if (!ReadFile(file, r, sizeof r, &done, &ov) || done != sizeof r || *(const unsigned *)r != wl_crc32(r + 4, sizeof r - 4) ||
        memcmp(r + 4, "SB", 2) || memcmp(r + 4, r + 8, 4))
        return;
    int pairA = r[0x32] == 2 && r[0x37] == 1;
    if (k ? pairA && r[0x2B] == k : !pairA || r[0x2B] > 2)
        return; // as it should be; alone, another pair or seat (set by hand) left as it is
    r[0x2B] = (unsigned char)k;
    r[0x32] = k ? 2 : 0;
    r[0x37] = k ? 1 : 0;
    *(unsigned *)r = wl_crc32(r + 4, sizeof r - 4);
    for (DWORD copy = ID_SETTINGS; copy <= ID_SETTINGS + ID_SETTINGS_SIZE; copy += ID_SETTINGS_SIZE)
    {
        memset(&ov, 0, sizeof ov);
        ov.Offset = copy;
        WriteFile(file, r, sizeof r, &done, &ov);
    }
    if (k)
        wl_log("eeprom: shop battle settings: pair A, SEAT NUMBER %d (cabinet %d of LINK)", k, k);
    else
        wl_log("eeprom: shop battle settings: a cabinet alone again (pair Z), as before LINK");
}

static void eeprom_system(HANDLE file)
{
    unsigned char r[RECORD];
    if (!record_read(file, r, 0))
    {
        memset(r, 0, sizeof r);
        r[0x0C] = 4; // export, as keychip.appboot.region
        memcpy(r + 0x0F, "AAMN-01A00000001", 16); // made up
        record_write(file, r, 0);
        wl_log("eeprom: AM_SYSDATA_STATIC written (region export, serial AAMN-01A00000001)");
    }
    // Linked cabinets (LINK, Initial D's shop battle): each its own main board serial, AAMN-01A0000000<k>
    // for cabinet k. The games tell the cabinets of the shop apart by it (Initial D 8's WatchReport
    // carries it): with the same made-up one everywhere, the twin seat is never found (timeout(pair))
    if (wl_link_count() > 0 && wl_link_cabinet() >= 1 && wl_link_cabinet() <= 9 && !memcmp(r + 0x0F, "AAMN-01A0000000", 15))
    {
        char own = (char)('0' + wl_link_cabinet());
        if (r[0x0F + 15] != own)
        {
            r[0x0F + 15] = (unsigned char)own;
            record_write(file, r, 0);
            wl_log("eeprom: main board serial AAMN-01A0000000%c, cabinet %d of LINK", own, wl_link_cabinet());
        }
    }
    // No LINK: the made-up serial of a cabinet alone, in place of a cabinet's number left by LINK
    else if (wl_link_count() <= 0 && !memcmp(r + 0x0F, "AAMN-01A0000000", 15) && r[0x0F + 15] >= '2' && r[0x0F + 15] <= '9')
    {
        r[0x0F + 15] = '1';
        record_write(file, r, 0);
        wl_log("eeprom: main board serial AAMN-01A00000001 again (no LINK)");
    }
    eeprom_pair(file);
    if (!g_game->freePlayOption)
        return;
    int free = wl_game_option_bool("FREE_PLAY");
    if (!record_read(file, r, RECORD))
    {
        // The game writes its own (Initial D 6, 7 and 8: their values, not Sonic's: free play at the next start)
        if (!free || g_game->freePlayOption == 2)
        {
            if (free)
                wl_log("eeprom: no AM_SYSDATA_CREDIT yet (the game writes it): free play from the next start");
            return;
        }
        memcpy(r, g_creditDefault, sizeof r);
    }
    if (r[0x0A] != free)
    {
        r[0x0A] = (unsigned char)free;
        record_write(file, r, RECORD);
        wl_log("eeprom: AM_SYSDATA_CREDIT set to %s", free ? "free play" : "coins");
    }
}

static void eeprom_io(void *data, int length, int offset, int write)
{
    if (offset + length > EEPROM_SIZE)
        length = EEPROM_SIZE - offset;
    if (length <= 0)
        return;
    wl_busy_enter();
    if (g_eepromFile == INVALID_HANDLE_VALUE)
    {
        wchar_t path[MAX_PATH], buf[MAX_PATH * 2];
        swprintf(path, MAX_PATH, L"%swl_eeprom.bin", g_dir);
        const wchar_t *at = wl_files_write_path(path, buf, MAX_PATH * 2); // with --write-dir, the game's folder untouched
        g_eepromFile = CreateFileW(at, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
        if (g_eepromFile != INVALID_HANDLE_VALUE)
            eeprom_system(g_eepromFile);
    }
    OVERLAPPED ov;
    memset(&ov, 0, sizeof ov);
    ov.Offset = (DWORD)offset;
    DWORD done = 0;
    if (write)
        WriteFile(g_eepromFile, data, (DWORD)length, &done, &ov);
    else if (!ReadFile(g_eepromFile, data, (DWORD)length, &done, &ov) || done < (DWORD)length)
        memset((unsigned char *)data + done, 0, length - done); // past the file's end: blank
    wl_busy_leave();
}

static BOOL smbus_ioctl(DWORD code, const void *in, DWORD inSize, void *out, DWORD outSize, DWORD *returned)
{
    if (code == MXSMBUS_IOCTL_GET_VERSION && outSize >= 4)
    {
        // 1 on every board: Initial D 8's amEepromInit (+0x97e695) and amDipsw (+0x965fa4) refuse
        // another low word, the 0x100 of its other drivers too ("Unknown SMBUS Driver Protocol")
        *(DWORD *)out = 1;
        *returned = 4;
        return TRUE;
    }
    int ex = code == MXSMBUS_IOCTL_REQUEST_EX;
    DWORD size = ex ? 39 : 37;
    if ((code != MXSMBUS_IOCTL_REQUEST && !ex) || inSize < size || outSize < size)
        return zero_ioctl(code, in, inSize, out, outSize, returned);
    unsigned char *r = (unsigned char *)out;
    memmove(r, in, size);
    int protocol = r[1];
    int address = ex ? *(WORD *)(r + 2) : r[2];
    int command = ex ? *(WORD *)(r + 4) : r[3];
    int length = ex ? r[6] : r[4];
    unsigned char *data = r + (ex ? 7 : 5);
    if (length > 32)
        length = 32;
    unsigned char *regs = g_smbusRegs[address & 0x7F];
    switch (protocol)
    {
    case 4: // write a byte
        regs[command & 0xFF] = data[0];
        break;
    case 5: // read a byte
        data[0] = address == PCA9535_ADDRESS && command < 2 ? pca9535_input(command) : regs[command & 0xFF];
        break;
    case 8: // write a block
        eeprom_io(data, length, command, 1);
        break;
    case 9: // read a block
        eeprom_io(data, length, command, 0);
        break;
    }
    static int logged;
    if (protocol != 9 && logged++ < 40)
        wl_log("smbus: protocol %d address %02x command %04x length %d data %02x", protocol, address, command, length, data[0]);
    r[0] = 0; // done
    *returned = size;
    return TRUE;
}

static const WlVirtualDevice g_smbus = {"\\\\.\\mxsmbus", smbus_ioctl, NULL, NULL, NULL, NULL};

// The RingWide's amLib finds the SMBus driver by its interface (amEepromInit, K.O. Drive +0x7b1012)
static const GUID g_smbusInterface = {0x5C49E1FE, 0x3FEC, 0x4B8D, {0xA4, 0xB5, 0x76, 0xBE, 0x70, 0x25, 0xD8, 0x42}};

// ------------------------------------------------------------------------------
// columba: reads the PC's physical memory. amOemstring (+0x807740) reads the BIOS area
// 0xF0000-0xFFFFF, looks for the legacy DMI entry point "_DMI_" (table length at +6, address at
// +8), reads the table and keeps, by their order in each structure: type 0 strings 1 and 2 (BIOS
// version, date), type 1 string 0 (maker: "NEC" is a RingEdge, "Supermicro" or "Advantech" a
// RingWide), type 11 string 2 (the platform: "AAL" a RingEdge, "AAM" a RingWide; amLib takes it
// first, K.O. Drive +0x7bbcd6). Request: address (8 bytes), access width, byte count. It
// wants all 64 KB of the table's read back even past 1 MB: the table is put below, at 0xE0000.
// ------------------------------------------------------------------------------

#define COLUMBA_IOCTL_READ 0x9C406104
#define BIOS_AREA 0xE0000 // to 0xFFFFF: the DMI table, then the BIOS with its entry point

static unsigned char g_bios[0x20000];

// A structure: its formatted area (its fields, the header's 4 bytes then fields), then its strings.
// The fields give each string's number (type 0: vendor 1, version 2, date 3; type 1: maker 1,
// product 2; type 11: their count), which Sega Racing Classic's amOemstring reads (with the header
// alone it finds neither the maker nor the platform: its backup has no device, its test menu's
// settings are lost); K.O. Drive's takes the strings in their order
static int dmi_structure(unsigned char *p, int type, WORD handle, const unsigned char *fields, int fieldCount, const char *const *strings,
                         int count)
{
    int n = 0;
    p[n++] = (unsigned char)type;
    p[n++] = (unsigned char)(4 + fieldCount);
    p[n++] = (unsigned char)handle;
    p[n++] = (unsigned char)(handle >> 8);
    memcpy(p + n, fields, fieldCount);
    n += fieldCount;
    for (int i = 0; i < count; i++)
    {
        size_t len = strlen(strings[i]) + 1;
        memcpy(p + n, strings[i], len);
        n += (int)len;
    }
    if (!count)
        p[n++] = 0;
    p[n++] = 0;
    return n;
}

static void build_bios(void)
{
    static const char *const bios[] = {"American Megatrends Inc.", "080015", "05/21/2010"};
    const char *const system[] = {g_game->maker, g_game->board};
    const char *const oem[] = {"SEGA", g_game->board, g_game->platform};
    unsigned char *table = g_bios;
    // Type 0: vendor, version, its segment F000, date, size 64 KB, characteristics; type 1 (2.0):
    // maker, product, version and serial none; type 11: 3 strings
    static const unsigned char biosFields[14] = {1, 2, 0x00, 0xF0, 3, 0, 0x80, 0, 0, 0, 0, 0, 0, 0};
    static const unsigned char systemFields[4] = {1, 2, 0, 0};
    static const unsigned char oemFields[1] = {3};
    int n = 0;
    n += dmi_structure(table + n, 0, 0, biosFields, sizeof biosFields, bios, 3);
    n += dmi_structure(table + n, 1, 1, systemFields, sizeof systemFields, system, 2);
    n += dmi_structure(table + n, 11, 2, oemFields, sizeof oemFields, oem, 3);
    n += dmi_structure(table + n, 127, 3, NULL, 0, NULL, 0);
    // The table's length given as 0x800, zeros after its end (127): a real BIOS's table is long, and
    // Sega Racing Classic's amOemstring stops once a count of its own (each string's characters and
    // a byte of each structure) reaches it. With the 120 bytes really used it stops after the BIOS's
    // structure, the maker and the platform never read. A filler structure (type 126) would not do:
    // Initial D 6's amOemstring refuses an extra one
    n = 0x800;

    unsigned char *ep = g_bios + 0x10000; // the 15-byte DMI entry point, at 0xF0000
    memcpy(ep, "_DMI_", 5);
    *(WORD *)(ep + 6) = (WORD)n;
    *(DWORD *)(ep + 8) = BIOS_AREA;
    *(WORD *)(ep + 12) = 4; // structures
    ep[14] = 0x24;          // DMI 2.4
    unsigned char sum = 0;
    for (int i = 0; i < 15; i++)
        sum += ep[i];
    ep[5] = (unsigned char)(0x100 - sum);
}

static BOOL columba_ioctl(DWORD code, const void *in, DWORD inSize, void *out, DWORD outSize, DWORD *returned)
{
    if (code != COLUMBA_IOCTL_READ || inSize < 16)
        return zero_ioctl(code, in, inSize, out, outSize, returned);
    const unsigned char *req = (const unsigned char *)in;
    ULONGLONG address = *(const ULONGLONG *)req;
    DWORD count = *(const DWORD *)(req + 12);
    if (count > outSize)
        count = outSize;
    for (DWORD i = 0; i < count; i++)
    {
        ULONGLONG a = address + i;
        ((unsigned char *)out)[i] = a >= BIOS_AREA && a < BIOS_AREA + sizeof g_bios ? g_bios[a - BIOS_AREA] : 0;
    }
    *returned = count;
    return TRUE;
}

static const WlVirtualDevice g_columba = {"\\\\.\\columba", columba_ioctl, NULL, NULL, NULL, NULL};

// ------------------------------------------------------------------------------
// The JVS I/O board: Sega's type 3 board (837-14572). Analog channels 0 steering, 1 accelerator,
// 2 brake; the switches of player 1 are the game's own.
// ------------------------------------------------------------------------------

// The inputs all the games have, first in each game's table
enum
{
    IN_STEERING,
    IN_GAS,
    IN_BRAKE,
    IN_START,
    IN_SERVICE,
    IN_TEST,
    IN_COIN,
    IN_COMMON
};

#define COMMON_INPUTS                                         \
    {"Steering", "P1_Steer", WL_INPUT_AXIS, 0, 255, 128},     \
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 0, 255, 0},    \
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 0, 255, 0},        \
    {"Start", "P1_Start", WL_INPUT_SWITCH, 0, 1, 0},          \
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},      \
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},               \
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0}

// Initial D: byte 0 bit 7 Start, 6 Service, 5 to 2 the shifter's up, down, left, right, 1 the view
enum
{
    ID6_VIEW = IN_COMMON,
    ID6_GEAR_UP,
    ID6_GEAR_DOWN,
    ID6_GEAR1,                // to Gear6
    ID6_CARD = ID6_GEAR1 + 6, // P1_Card, for picodaemon (Initial D 7 and 8)
    ID6_SHIFT_UP,
    ID6_SHIFT_DOWN,
    ID6_SELECT_UP, // the menus' UP, DOWN, LEFT and RIGHT buttons
    ID6_SELECT_DOWN,
    ID6_SELECT_LEFT,
    ID6_SELECT_RIGHT,
    ID6_MENU_UP, // the same buttons from MenuUp... (the d-pad by default), apart from SelectUp... that
    ID6_MENU_DOWN, // other games read together with View1 to View4 (Sega World Drivers Championship,
    ID6_MENU_LEFT, // Road Fighters 3D)
    ID6_MENU_RIGHT,
    ID6_COUNT
};

static WlInput g_id6Inputs[ID6_COUNT] = {
    COMMON_INPUTS,
    {"ViewChange", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"GearUp", "GearUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"GearDown", "GearDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear1", "Gear1", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear2", "Gear2", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear3", "Gear3", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear4", "Gear4", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear5", "Gear5", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear6", "Gear6", WL_INPUT_SWITCH, 0, 1, 0},
    {"Card", "P1_Card", WL_INPUT_SWITCH, 0, 1, 0},
    {"LeverUp", "LeverUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"LeverDown", "LeverDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Up", "SelectUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"Down", "SelectDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"Left", "SelectLeft", WL_INPUT_SWITCH, 0, 1, 0},
    {"Right", "SelectRight", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuUp", "MenuUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuDown", "MenuDown", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuLeft", "MenuLeft", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuRight", "MenuRight", WL_INPUT_SWITCH, 0, 1, 0},
};

// The menus' buttons UP, DOWN, LEFT and RIGHT (the cabinet's UP SW... with their lamps, apart from the
// lever: its wiring diagram) on player 1's bits 13 to 10, from SelectUp... or MenuUp... (the d-pad);
// the lever's up and down on player 2's, made by id_shifter()
static const int g_id6Switches[][2] = {{IN_START, 15},       {IN_SERVICE, 14},      {ID6_SELECT_UP, 13}, {ID6_SELECT_DOWN, 12},
                                       {ID6_SELECT_LEFT, 11}, {ID6_SELECT_RIGHT, 10}, {ID6_VIEW, 9},
                                       {ID6_MENU_UP, 13},     {ID6_MENU_DOWN, 12},    {ID6_MENU_LEFT, 11}, {ID6_MENU_RIGHT, 10}};

// The lever of Initial D 6, 7 and 8 is sequential: up (shift up) and down (shift down) on player 2's
// byte 0 bits 13 and 12, the only lever switches the games read (Initial D 8 +0x37d84c, Initial D 7
// +0x337bf8, Initial D 6 +0x319528 make their pad's shift bits from them; the test menu's GEAR
// POSITION shows UP, DOWN or N). No left, no right, no H gate: 1st, 3rd and 5th sent as an H lever's
// mix are all "up", 2nd, 4th and 6th all "down", the car stuck between 1st and 2nd.
// What the controls do:
// - GearUp / GearDown, LeverUp / LeverDown: the lever pushed up or pulled down while held;
// - Gear1 to Gear6 (an H lever's buttons, a Logitech shifter's): the lever pushed or pulled once per
//   gear between the one counted here and the one chosen (60 ms each, 60 ms back to the middle). The
//   count follows GearUp / GearDown too, 1st to 6th, and goes back to 1st when a race starts
//   (id_race_trace: Initial D 8 says when one is made), from where it follows the H lever again.
// The menus' buttons are apart (SelectUp...).
static volatile LONG g_idRaceStart;

#ifndef _WIN64
// Initial D 6, 7 and 8's manual gearbox, in the car's update (the car's gearbox [car+0xf8c] on 6, +0xfcc on
// 7, +0x1018 on 8): with the MT flag set, the pad's bit 15 takes the gear down and bit 16 up, up to the
// car's top gear, never to 0 (neutral is put back to 1st). An H lever's gear is written there by
// id_manual_gear, from the game's own thread, each frame its gear button is held: the car is in the
// lever's gear whatever gear the race started in (their story races start rolling, in 4th or 5th).
// Without the hook (another build, Initial D 6's packed program) Gear1 to Gear6 stay pushes and pulls
// counted from 1st.
static volatile LONG g_idManualHook; // the hook is in
static volatile LONG g_idHGear;      // the H lever's gear held, 0 none
#endif

static unsigned short id_shifter(void)
{
    static int gear = 1, was[9], target, step, logged;
    static DWORD stepEnd;
    int raceStart = InterlockedExchange(&g_idRaceStart, 0);
    if (raceStart)
    {
        gear = 1;
        step = 0;
    }
    const WlInput *in = g_game->inputs;
    int up = wl_input_get(&in[ID6_SHIFT_UP]) || wl_input_get(&in[ID6_GEAR_UP]);
    int down = wl_input_get(&in[ID6_SHIFT_DOWN]) || wl_input_get(&in[ID6_GEAR_DOWN]);
    // was[0..5] Gear1..Gear6, 6 GearUp, 7 GearDown
    int held = 0;
    for (int i = 0; i < 8; i++)
    {
        int now = wl_input_get(&in[i < 6 ? ID6_GEAR1 + i : i == 6 ? ID6_GEAR_UP : ID6_GEAR_DOWN]);
        if (i < 6 && now)
            held = i + 1;
        if (now && !was[i])
        {
            if (i == 6 && gear < 6)
                gear++;
            else if (i == 7 && gear > 1)
                gear--;
        }
        was[i] = now;
    }
#ifndef _WIN64
    if (g_idManualHook) // the game takes the H lever's gear itself (id_manual_gear)
    {
        InterlockedExchange(&g_idHGear, held);
        held = 0;
        target = 0;
    }
#endif
    if (held && (held != was[8] || raceStart)) // a gear chosen, or the lever's gear again after a race starts
        target = held;
    was[8] = held;
    // An H lever: one push or pull at a time, the count moved when it ends
    DWORD now = GetTickCount();
    if (step && (LONG)(now - stepEnd) >= 0)
    {
        if (step == 1 || step == -1)
        {
            gear += step;
            step *= 2; // back to the middle
            stepEnd = now + 60;
        }
        else
            step = 0;
    }
    if (target == gear)
        target = 0;
    if (!step && target && !up && !down)
    {
        step = target > gear ? 1 : -1;
        stepEnd = now + 60;
    }
    if (gear != logged)
    {
        wl_log("%s: shifter: gear %d counted", g_game->name, gear);
        logged = gear;
    }
    if (step == 1)
        up = 1;
    else if (step == -1)
        down = 1;
    return (unsigned short)(up ? 0x2000 : down ? 0x1000 : 0);
}

#ifndef _WIN64
// A race's start: the game's sequence made for it, as its trace says ("Create seqRace", "Create
// seqStoryRace", "Create seqTARace", "Create seqNetRace", "Create seqTagRace"...; not seqRaceTest)
static int id_race_created(const char *text)
{
    if (strncmp(text, "Create seq", 10))
        return 0;
    const char *name = text + 10, *end = name;
    while ((*end >= 'A' && *end <= 'Z') || (*end >= 'a' && *end <= 'z'))
        end++;
    return end - name >= 4 && !strncmp(end - 4, "Race", 4);
}

// Initial D 8's traces: a printf (its format first) writing nowhere on a cabinet, the one each sequence
// calls as it is made ("Create seqRace": push of the text, then the call). Found from that text at the
// start rather than at an address; Initial D 6 and 7's builds have no such traces
static void(__cdecl *oIdTrace)(const char *, ...);

static void __cdecl id_trace(const char *format, ...)
{
    char text[1024];
    text[0] = 0;
    if (format && !IsBadReadPtr(format, 1))
    {
        va_list ap;
        va_start(ap, format);
        __try
        {
            _vsnprintf_s(text, sizeof text, _TRUNCATE, format, ap);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            snprintf(text, sizeof text, "%.200s", format);
        }
        va_end(ap);
    }
    if (id_race_created(text))
    {
        InterlockedExchange(&g_idRaceStart, 1);
        wl_log("%s: %s: a race begins, the shifter's count back to 1st", g_game->name, text);
    }
    oIdTrace("%s", text);
}

static void id_race_trace(void)
{
    unsigned char *base = (unsigned char *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    int count = nt->FileHeader.NumberOfSections;
    static const char name[] = "Create seqRace"; // with its 0
    unsigned char *text = NULL;
    for (int k = 0; k < count && !text; k++)
    {
        unsigned char *p = base + sec[k].VirtualAddress;
        DWORD n = sec[k].Misc.VirtualSize;
        for (DWORD i = 0; i + sizeof name <= n; i++)
            if (p[i] == 'C' && !memcmp(p + i, name, sizeof name))
            {
                text = p + i;
                break;
            }
    }
    unsigned char *target = NULL;
    for (int k = 0; k < count && text && !target; k++)
    {
        if (!(sec[k].Characteristics & IMAGE_SCN_MEM_EXECUTE))
            continue;
        unsigned char *p = base + sec[k].VirtualAddress;
        DWORD n = sec[k].Misc.VirtualSize;
        for (DWORD i = 0; i + 21 <= n && !target; i++)
        {
            if (p[i] != 0x68 || *(unsigned char **)(p + i + 1) != text)
                continue;
            // The call after the push, instruction by instruction: only a register's push or pop and a
            // move or test between two registers may come between them (8 Infinity: mov esi, ecx), so
            // that no 0xE8 inside another instruction (an immediate, a displacement) is taken for a call
            DWORD j = i + 5;
            for (int skipped = 0; skipped < 4 && j + 5 <= n && p[j] != 0xE8; skipped++)
            {
                if (p[j] >= 0x50 && p[j] <= 0x5F)
                    j += 1;
                else if ((p[j] == 0x8B || p[j] == 0x89 || p[j] == 0x85 || p[j] == 0x33 || p[j] == 0x31) && p[j + 1] >= 0xC0)
                    j += 2;
                else
                    break;
            }
            if (j + 5 <= n && p[j] == 0xE8)
            {
                unsigned char *t = p + j + 5 + *(LONG *)(p + j + 1);
                if (t >= base && t < base + nt->OptionalHeader.SizeOfImage)
                    target = t;
            }
        }
    }
    if (!target)
    {
        wl_log("%s: no race traces in this build: the shifter's count stays from one race to the next", g_game->name);
        return;
    }
    wl_log("%s: its traces' printf found at exe+0x%x", g_game->name, (unsigned)(target - base));
    wl_hook_code(target, (void *)id_trace, (void **)&oIdTrace, "the game's traces (a race's start: the shifter's count back to 1st)");
}
#endif

// P1_Card (Insert by default) for picodaemon's card unit (cardrw.cpp), another process that has no
// controls of its own: the game's process writes the action's state in a shared memory
#define ID_CARD_SHARED L"Local\\windowsloader-initiald-card"
struct IdCardShared
{
    volatile LONG writer; // the game's process id, 0 before it writes
    volatile LONG held;
};

static void id_card_publish(int held)
{
    static IdCardShared *shared;
    static int tried;
    if (!shared && !tried)
    {
        tried = 1;
        HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(IdCardShared), ID_CARD_SHARED);
        if (map)
            shared = (IdCardShared *)MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(IdCardShared));
        if (shared)
            wl_log("%s: P1_Card goes to picodaemon's card unit (shared memory)", g_game->name);
    }
    if (shared)
    {
        InterlockedExchange(&shared->held, held);
        InterlockedExchange(&shared->writer, (LONG)GetCurrentProcessId());
    }
}

// K.O. Drive: one button, Start and the weapon (byte 0 bit 1, as its test mode shows it), and
// Service (bit 6); Test and Service are also the board's push buttons (pca9535_input)
enum
{
    KOD_COUNT = IN_COMMON
};

static WlInput g_kodInputs[KOD_COUNT] = {COMMON_INPUTS};

static const int g_kodSwitches[][2] = {{IN_START, 9}, {IN_SERVICE, 14}};

// Let's Go Safari (GameSampR_RingWide.exe, 2014): a jeep, its test mode (GameTestR_RingWide.exe)
// shows the wheel (HANDLE), the four course buttons, a lever (up, down), firework, horn, wiper and
// view change. The game wants the I/O board 837-14895 (6402 "JVS I/O board does not fulfill the
// game spec" otherwise, +0x17100): one player, 14 switches, at least 16 outputs. Its test mode
// reads three switch bytes: the course buttons byte 1 bits 7 to 4, view, wiper, horn and firework
// bits 0 to 3; the lever byte 2 bits 2 (up) and 3 (down), the wheel's switches bits 6 (left) and
// 7 (right). The wheel on channel 0
enum
{
    LGS_COURSE1 = IN_COMMON,
    LGS_COURSE2,
    LGS_COURSE3,
    LGS_COURSE4,
    LGS_VIEW,
    LGS_WIPER,
    LGS_HORN,
    LGS_FIREWORK,
    LGS_LEVER_UP,
    LGS_LEVER_DOWN,
    LGS_COUNT
};

static WlInput g_lgsInputs[LGS_COUNT] = {
    COMMON_INPUTS,
    {"Course1", "View1", WL_INPUT_SWITCH, 0, 1, 0},
    {"Course2", "View2", WL_INPUT_SWITCH, 0, 1, 0},
    {"Course3", "View3", WL_INPUT_SWITCH, 0, 1, 0},
    {"Course4", "View4", WL_INPUT_SWITCH, 0, 1, 0},
    {"ViewChange", "ViewChange", WL_INPUT_SWITCH, 0, 1, 0},
    {"Wiper", "Wiper", WL_INPUT_SWITCH, 0, 1, 0},
    {"Horn", "Overtake", WL_INPUT_SWITCH, 0, 1, 0},
    {"Firework", "Action", WL_INPUT_SWITCH, 0, 1, 0},
    {"LeverUp", "GearUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"LeverDown", "GearDown", WL_INPUT_SWITCH, 0, 1, 0},
};

static const int g_lgsSwitches[][2] = {{IN_SERVICE, 14}, {LGS_COURSE1, 7}, {LGS_COURSE2, 6}, {LGS_COURSE3, 5}, {LGS_COURSE4, 4},
                                       {LGS_VIEW, 0},    {LGS_WIPER, 1},   {LGS_HORN, 2},    {LGS_FIREWORK, 3}};

// Test, held 2.5 s at least on Initial D 6, 7 and 8: their test menus take a press only seen across
// their slow polls (a 0.4 s press is lost, 1.5 s works one time in two, 2.5 s always)
static int held_at_least(int input, DWORD ms, DWORD *since)
{
    int p = wl_input_get(&g_game->inputs[input]);
    if (strcmp(g_game->name, "initiald6") && strcmp(g_game->name, "initiald7") && strcmp(g_game->name, "initiald8"))
        return p;
    DWORD now = GetTickCount();
    if (p)
    {
        if (!*since)
            *since = now | 1;
        return 1;
    }
    if (*since && now - *since < ms)
        return 1;
    *since = 0;
    return 0;
}

static int test_pressed(void)
{
    static DWORD since;
    return held_at_least(IN_TEST, 2500, &since);
}



static unsigned char pca9535_input(int port)
{
    if (port == 0)
        return 0xFF;
    unsigned char v = 0xFF;
    if (test_pressed())
        v &= ~0x04;
    // Initial D 6, 7 and 8's test menus count Service from the JVS board and from this button each, this
    // one read seldom: from both, a press moves the cursor once or twice. The JVS board's alone there.
    if (wl_input_get(&g_game->inputs[IN_SERVICE]) && strcmp(g_game->name, "initiald6") && strcmp(g_game->name, "initiald7") &&
        strcmp(g_game->name, "initiald8"))
        v &= ~0x08;
    return v;
}

// Sonic & Sega All-Stars Racing, as its test mode (gametest.exe) shows them: byte 0 bit 7 Start,
// 6 Service, byte 1 bit 0 the item button; the third channel is its drift pedal
enum
{
    SSR_ITEM = IN_COMMON,
    SSR_COUNT
};

static WlInput g_ssrInputs[SSR_COUNT] = {
    COMMON_INPUTS,
    {"Item", "Action", WL_INPUT_SWITCH, 0, 1, 0},
};

static const int g_ssrSwitches[][2] = {{IN_START, 15}, {IN_SERVICE, 14}, {SSR_ITEM, 8}};

// Sega Racing Classic (d1a.exe, 2009), as its test mode reads them (+0xdb690): player 1's byte 0
// bit 7 Start, 6 Service, 5..2 the views VR SW1 to VR SW4; the 4-speed H shifter on player 2's
// byte 0, bit 5 up, 4 down, 3 left: SHIFT1 left and up, SHIFT2 left and down, SHIFT3 up, SHIFT4
// down. A real lever stays in its gear: the gear here is kept, chosen by Gear1..Gear4 or stepped
// by GearUp / GearDown
enum
{
    SRC_VIEW1 = IN_COMMON,
    SRC_VIEW2,
    SRC_VIEW3,
    SRC_VIEW4,
    SRC_GEAR1,
    SRC_GEAR2,
    SRC_GEAR3,
    SRC_GEAR4,
    SRC_GEAR_UP,
    SRC_GEAR_DOWN,
    SRC_COUNT
};

static WlInput g_srcInputs[SRC_COUNT] = {
    COMMON_INPUTS,
    {"View1", "View1", WL_INPUT_SWITCH, 0, 1, 0},
    {"View2", "View2", WL_INPUT_SWITCH, 0, 1, 0},
    {"View3", "View3", WL_INPUT_SWITCH, 0, 1, 0},
    {"View4", "View4", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear1", "Gear1", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear2", "Gear2", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear3", "Gear3", WL_INPUT_SWITCH, 0, 1, 0},
    {"Gear4", "Gear4", WL_INPUT_SWITCH, 0, 1, 0},
    {"GearUp", "GearUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"GearDown", "GearDown", WL_INPUT_SWITCH, 0, 1, 0},
};

static const int g_srcSwitches[][2] = {{IN_START, 15}, {IN_SERVICE, 14}, {SRC_VIEW1, 13},
                                       {SRC_VIEW2, 12}, {SRC_VIEW3, 11}, {SRC_VIEW4, 10}};

// The H shifter's gear (1..4), on player 2's switches
static unsigned short src_shifter(void)
{
    static int gear = 1, was[6];
    const WlInput *in = g_game->inputs;
    for (int i = 0; i < 6; i++)
    {
        int now = wl_input_get(&in[SRC_GEAR1 + i]);
        if (now && !was[i])
        {
            if (i < 4)
                gear = i + 1;
            else if (i == 4 && gear < 4)
                gear++;
            else if (i == 5 && gear > 1)
                gear--;
        }
        was[i] = now;
    }
    // byte 0 in bits 15..8: up 0x2000, down 0x1000, left 0x0800
    static const unsigned short bits[4] = {0x2800, 0x1800, 0x2000, 0x1000};
    return bits[gear - 1];
}

// Sega Racing Classic's drive board and lamps: Daytona USA's Model 2 drive board, not Sega Rally's
// (their commands have nothing in common). The game's I/O layer keeps a Model 2 cabinet's output word
// for each player at 0x834C18 + 4 * player (+0x416c70 writes it each frame; FFBArcadePlugin's
// SegaRacingClassic.cpp reads its byte at 0x834C19), never sent out here. Player 1's bytes 0 and 2
// are the lamps, byte 1 the drive board's port. Its commands, those of its test menu's DRIVE BD TEST
// included, are Daytona USA's board's, played as model2drive.h plays them (the cabinet's
// panel spring, DRIVE_DIP and PANEL_SPRING as for Daytona Championship USA). The command and the
// lamps also go to the network outputs (RawDrive, RawLamps). The board answers its requests on the
// JVS board's switches, as the cabinet wires it (src_board_answer).
#define SRC_OUTPUTS 0x834C18

static volatile LONG g_srcSteering = 128;            // the wheel as the JVS board gives it, 0..255
// [Game.src] DRIVE_DIP (0..7, 4 by default: Supermodel's ForceFeedbackStrength 5),
// PANEL_SPRING (percent)
static volatile LONG g_srcDip = 4, g_srcPanel = 20;
static volatile LONG g_srcKnown;                     // the known build: its outputs read

// The lamps, as its OUTPUT TEST lights them one by one: player 1's byte 0 bit 2 Start, 3 VR1, 4 VR3, 5
// Leader, 6 VR2, 7 VR4; byte 2 bits 0 to 5 the woofer's LEDs R, G, B and the rear's R, G, B. Sent as
// they are, byte 0 in RawLamps and byte 2 in RawLamps1, as BackForceFeeder reads a Model 2 game's
// lamps (the latch's byte); lamp k is bit 7 - k % 8 of byte k / 8, named here in that order
static const char *g_srcLampNames[16] = {"VR4", "VR2", "Leader", "VR3", "VR1", "Start", "-", "-",
                                         "-", "-", "Rear LED B", "Rear LED G", "Rear LED R", "Woofer LED B", "Woofer LED G", "Woofer LED R"};
static const char *const g_srcLampOutputs[16] = {"LampView4", "LampView2", "LampLeader", "LampView3", "LampView1", "LampStart", NULL, NULL,
                                                 NULL, NULL, "LampRearBlue", "LampRearGreen", "LampRearRed",
                                                 "LampWooferBlue", "LampWooferGreen", "LampWooferRed"};

static unsigned char src_command(void)
{
    return (unsigned char)~*(volatile const unsigned char *)(SRC_OUTPUTS + 1);
}

// The board's answer on player 1's and 2's switches (+0x435116 reads it): bit 0 player 1's switch 7
// (JVS button 1), bit 1 player 2's, bits 2 and 3 the players' button 2, 4 and 5 button 3, 6 and 7
// button 4, a closed switch a 0. Only the wheel's position is answered (the race takes the wheel's
// centre from it, +0x4c42fc; the test menu's STEERING VOL): the game uses no other answer, and the test
// menu's DIP switches then read OFF
static void src_board_answer(WlJvsState *s, int steering)
{
    if (!g_srcKnown)
        return;
    unsigned char answer = src_command() == 0x83 ? (unsigned char)steering : 0xFF;
    static const unsigned short buttons[4] = {0x0200, 0x0100, 0x0080, 0x0040}; // JVS buttons 1 to 4
    for (int k = 0; k < 8; k++)
        if (!(answer & (1 << k)))
            s->player[k & 1] |= buttons[k >> 1];
}

static DWORD WINAPI src_board_thread(LPVOID)
{
    WlM2Board board;
    wl_m2_board_init(&board);
    int lastCommand = -1, lastLamps = -1, logged = 0, told = 0;
    DWORD lastWords[2] = {0xFFFFFFFF, 0xFFFFFFFF};
    double sent = 0;
    LARGE_INTEGER freq, before, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&before);
    for (;;)
    {
        Sleep(4);
        QueryPerformanceCounter(&now);
        double ms = (now.QuadPart - before.QuadPart) * 1000.0 / freq.QuadPart;
        before = now;
        DWORD words[2] = {*(volatile const DWORD *)SRC_OUTPUTS, *(volatile const DWORD *)(SRC_OUTPUTS + 4)};
        // The words but the drive board's byte (logged below), each change (the first 200): the
        // lamps, and whatever else the output test lights
        if (told < 200 && ((words[0] & 0xFFFF00FF) != (lastWords[0] & 0xFFFF00FF) || words[1] != lastWords[1]))
        {
            told++;
            wl_log("src: output words %08lx %08lx (lamps %02lx)", words[0], words[1], words[0] & 0xFF);
        }
        lastWords[0] = words[0];
        lastWords[1] = words[1];
        unsigned char c = (unsigned char)~(words[0] >> 8);
        int lamps = (int)(words[0] & 0xFF) | (int)((words[0] >> 16) & 0x3F) << 8;
        if (c != lastCommand)
        {
            wl_outputs_drive(&c, 1);
            if (logged < 300)
            {
                logged++;
                wl_log("driveboard: command %02x", c);
            }
            lastCommand = c;
        }
        if (lamps != lastLamps)
        {
            wl_outputs_gpo(0, (unsigned char)lamps);        // RawLamps: the latch's byte as it is
            wl_outputs_gpo(1, (unsigned char)(lamps >> 8)); // RawLamps1: the LEDs
            lastLamps = lamps;
        }
        double deflection = (g_srcSteering - 128) * 32767.0 / 128;
        double torque, spring, brake;
        wl_m2_board_play(&board, c, deflection, 0, ms, g_srcDip, g_srcPanel, &torque, &spring, &brake);
        // Sent when it changes by 256 in 32767 at least, or reaches or leaves 0
        double out = torque + brake + spring;
        if (fabs(out - sent) * 32767 >= 256 || (out == 0) != (sent == 0))
        {
            sent = out;
            wl_ffb_set_parts(torque, spring, brake, 0);
        }
    }
}

// The build whose addresses this module knows (d1a.exe, CRC-32 FC87F309): another one's motor
// command and amLib levels are elsewhere, its memory there left alone
#define SRC_KNOWN_CRC 0xFC87F309

static int src_known_build(const char *what)
{
    if (wl_game_exe_crc32() == SRC_KNOWN_CRC)
        return 1;
    wl_log("ringedge: d1a.exe CRC-32 %08lX, not the build windowsloader knows (%08X): %s left out", wl_game_exe_crc32(), SRC_KNOWN_CRC, what);
    return 0;
}

static void src_drive_board(int steering)
{
    static volatile LONG started;
    InterlockedExchange(&g_srcSteering, steering);
    if (InterlockedExchange(&started, 1))
        return;
    if (!src_known_build("its drive board and lamps (its output words read in its memory)"))
        return;
    wl_log("driveboard: Daytona USA's board (Model 2, EPR-16488A) played from the game's output word at 0x%X, its answers on the JVS "
           "buttons 1 to 4",
           SRC_OUTPUTS);
    wl_outputs_declare_drive();
    wl_outputs_name_lamps(WL_N("la borne Model 2 (lampes)"), g_srcLampNames, 16);
    wl_outputs_lamp_outputs(g_srcLampOutputs, 16);
    // Its JVS board's general purpose outputs carry other bytes (83, DC...), which BackForceFeeder
    // would get between the lamps' bytes: RawLamps from the output word only
    wl_outputs_lamps_from_module();
    InterlockedExchange(&g_srcKnown, 1);
    HANDLE t = CreateThread(NULL, 0, src_board_thread, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
}

static void src_apply_dip(const char *value)
{
    int v = atoi(value);
    InterlockedExchange(&g_srcDip, v < 0 ? 0 : v > 7 ? 7 : v);
}

static void src_apply_panel(const char *value)
{
    int v = atoi(value);
    InterlockedExchange(&g_srcPanel, v < 0 ? 0 : v > 100 ? 100 : v);
}

// Let's Go Safari's outputs (its output test): byte 0 bit 7 the coin blocker (set: off), 2 the
// vibration, 1 and 0 the course 1 and 2 lamps; byte 1 bits 7 to 2 the course 3 and 4, firework,
// horn, wiper and view change lamps. The vibration stays on while the jeep drives.
static volatile int g_lgsVibration;
#define LGS_LAMPS 14 // lamp k is bit 7 - k % 8 of byte k / 8
static const char *const g_lgsLampNames[LGS_LAMPS] = {"Coin blocker (1: off)", NULL, NULL, NULL, NULL, "Vibration", "Course 1", "Course 2",
                                                      "Course 3", "Course 4", "Firework", "Horn", "Wiper", "View change"};
static const char *const g_lgsLampOutputs[LGS_LAMPS] = {NULL, NULL, NULL, NULL, NULL, "vibration", "LampCourse1", "LampCourse2",
                                                        "LampCourse3", "LampCourse4", "LampFirework", "LampHorn", "LampWiper", "LampView1"};

static void lgs_output(const unsigned char *data, int length)
{
    int on = length > 0 && (data[0] & 0x04);
    if (on != g_lgsVibration)
        wl_log("outputs: vibration %s", on ? "on" : "off");
    g_lgsVibration = on;
}

static void jvs_state(WlJvsState *s)
{
    WlInput *in = g_game->inputs;
    static int coinWas;
    static unsigned short coins;
    int coin = wl_input_get(&in[IN_COIN]);
    if (coin && !coinWas)
        coins++;
    coinWas = coin;

    // Initial D 6, 7 and 8: Test on the board's push button alone (pca9535_input), as Service on the
    // JVS board alone: their test menus count each button from both places, and a press of Test could
    // be taken twice. The push button is the one that opens the test menu (its slow polls, the 2.5 s
    // of test_pressed: the JVS board is read far more often).
    s->system = test_pressed() && g_game->inputs != g_id6Inputs ? 0x80 : 0;
    for (int i = 0; i < g_game->switchCount; i++)
        if (wl_input_get(&in[g_game->switches[i][0]]))
            s->player[0] |= (unsigned short)(1u << g_game->switches[i][1]);
    if (g_game->inputs == g_srcInputs)
        s->player[1] |= src_shifter();
    if (g_game->inputs == g_id6Inputs)
    {
        s->player[1] |= id_shifter();
        id_card_publish(wl_input_get(&in[ID6_CARD]));
    }
    s->coins[0] = coins;
    int steering;
    if (!wl_servoboard_free_wheel(&steering))
        steering = wl_input_get(&in[IN_STEERING]);
    if (g_game->inputs == g_lgsInputs)
    {
        if (wl_input_get(&in[LGS_LEVER_UP]))
            s->player3[0] |= 0x04;
        if (wl_input_get(&in[LGS_LEVER_DOWN]))
            s->player3[0] |= 0x08;
        // The wheel's switches, HANDLE L and R in its test mode: the game reads no analog channel,
        // the wheel turned a quarter of the way closes one
        if (steering <= 96)
            s->player3[0] |= 0x40;
        if (steering >= 160)
            s->player3[0] |= 0x80;
        // The vibration, played as a light shake at 10 Hz
        wl_ffb_set_parts(0, 0, 0, g_lgsVibration ? (((GetTickCount() / 50) & 1) ? 0.25 : -0.25) : 0);
    }
    if (g_game->inputs == g_srcInputs)
    {
        src_drive_board(steering);
        src_board_answer(s, steering);
    }
    s->analog[0] = (unsigned short)(steering << 8);
    s->analog[1] = (unsigned short)(wl_input_get(&in[IN_GAS]) << 8);
    s->analog[2] = (unsigned short)(wl_input_get(&in[IN_BRAKE]) << 8);
}

// Initial D 6's, 7's and 8's lamps, as their OUTPUT TEST names them, one lit at a time
#define ID_LAMPS 20
static const char *const g_idLampNames[ID_LAMPS] = {"START BUTTON", "VIEW CHANGE", NULL, NULL, NULL, NULL, "UP BUTTON",
                                                     "DOWN BUTTON", "LEFT BUTTON", "RIGHT BUTTON"};
static const char *const g_idLampOutputs[ID_LAMPS] = {"LampStart", "LampView1", NULL, NULL, NULL, NULL, "LampUp",
                                                       "LampDown", "LampLeft", "LampRight"};

// Sonic & SEGA All-Stars Racing's, as gametest.exe's OUTPUT TEST names them, one lit at a time
static const char *const g_ssrLampNames[ID_LAMPS] = {"START", "RACE LEADER", "ITEM GREEN", NULL, "ITEM RED", "ITEM BLUE", "SIDE RED",
                                                      "SIDE GREEN", "SIDE BLUE", "SUBWOOF RED", "SUBWOOF GREEN", "SUBWOOF BLUE",
                                                      "SEAT RED", "SEAT GREEN", "SEAT BLUE"};
static const char *const g_ssrLampOutputs[ID_LAMPS] = {"LampStart", "LampLeader", "LampItemGreen", NULL, "LampItemRed", "LampItemBlue",
                                                        "LampSideRed", "LampSideGreen", "LampSideBlue", "LampWooferRed", "LampWooferGreen",
                                                        "LampWooferBlue", "LampSeatRed", "LampSeatGreen", "LampSeatBlue"};

// K.O. Drive's, as TestMode.exe's OUTPUT TEST names them, white being the three colours lit
static const char *const g_koLampNames[ID_LAMPS] = {NULL, "BILLBOARD", "START/WEAPON GREEN", NULL, "START/WEAPON RED", "START/WEAPON BLUE",
                                                     "LEFT SIDE RED", "LEFT SIDE GREEN", "LEFT SIDE BLUE",
                                                     "RIGHT SIDE RED", "RIGHT SIDE GREEN", "RIGHT SIDE BLUE"};
static const char *const g_koLampOutputs[ID_LAMPS] = {NULL, "LampMarquee", "LampStartGreen", NULL, "LampStartRed", "LampStartBlue",
                                                       "LampSideLRed", "LampSideLGreen", "LampSideLBlue",
                                                       "LampSideRRed", "LampSideRGreen", "LampSideRBlue"};

static WlJvsBoard g_jvs = {NULL, "SEGA ENTERPRISES,LTD.;I/O BD JVS;837-14572;Ver1.00;2005/10", 2, 2, 2, 8, 10, 20, jvs_state, NULL};

// ------------------------------------------------------------------------------
// PCP services
// ------------------------------------------------------------------------------

// An answer starts with the request's command and its value (amMasterCheckResponse +0x800620 wants
// them back), a "?" replaced by the value asked for; then the fields of that command. A field
// "code" other than 0 would be an error.
static const struct
{
    const char *command, *value, *fields;
} g_answers[] = {
    {"mxmaster.foreground.getcount", NULL, "count=1"}, // the game programs installed: 0 is error 0949
    {"keychip.appboot.region", "4", ""}, // export
    {"keychip.appboot.modeltype", "2", ""},
    {"keychip.appboot.systemflag", "0", ""},
    {"keychip.appboot.dvdflag", "00", ""}, // Initial D 8 asks it; windowsarcadeloader's pcp.rs answers 00
    {"keychip.appboot.networkaddr", "192.168.1.0", ""},
    {"keychip.billing.keyid", "A72E-01A12345678", ""}, // without KEYCHIP (game.h)
    // BillingTdRestoreNb accepts *pResult 2 or 3 as success (0/1 keep it busy or fail).
    {"keychip.tracedata.restore", "2", ""},
    {"keychip.version", "0104", ""},
};

// ArcServer's billing public key as SubjectPublicKeyInfo. SamaSignVerify base64s
// these bytes between -----BEGIN/END PUBLIC KEY-----, which is SPKI, not PKCS#1.
// The PCP property bag is only 256 bytes, so the key is written by
// BillingGetSignaturePubKey (+0x9e5e60) instead of keychip.billing.signaturepubkey.
static const unsigned char g_billingPubKey[] = {
    0x30, 0x81, 0x9F, 0x30, 0x0D, 0x06, 0x09, 0x2A, 0x86, 0x48, 0x86, 0xF7,
    0x0D, 0x01, 0x01, 0x01, 0x05, 0x00, 0x03, 0x81, 0x8D, 0x00, 0x30, 0x81,
    0x89, 0x02, 0x81, 0x81, 0x00, 0xC2, 0xF6, 0x18, 0xF5, 0x2E, 0xCE, 0xFD,
    0x8D, 0xE1, 0xB6, 0x02, 0xC6, 0xD7, 0x39, 0x6D, 0x94, 0xB3, 0xA2, 0x51,
    0xC5, 0x59, 0xD0, 0x94, 0x6C, 0xFF, 0xB0, 0x86, 0x3A, 0xF7, 0x2B, 0xDF,
    0x05, 0x38, 0xB9, 0xD8, 0x7A, 0x88, 0xBB, 0x9A, 0xD5, 0x12, 0x51, 0x46,
    0x0E, 0x5B, 0xCC, 0x08, 0xAB, 0x2E, 0x96, 0x33, 0x77, 0x38, 0x73, 0x40,
    0x69, 0xEC, 0x57, 0x10, 0x2E, 0x76, 0x74, 0xCD, 0x63, 0x26, 0xD5, 0x37,
    0xCB, 0x18, 0x76, 0x73, 0x66, 0x69, 0x39, 0x9F, 0xB2, 0x2F, 0xE8, 0x70,
    0xCF, 0xAF, 0x77, 0xA1, 0x0E, 0x06, 0xD6, 0x2E, 0x73, 0xA9, 0x46, 0xB5,
    0x6A, 0x64, 0x3C, 0x69, 0x00, 0x60, 0xF6, 0xBD, 0x06, 0xF8, 0xA7, 0x60,
    0xD6, 0xE0, 0x8D, 0xB1, 0x19, 0x4A, 0xA7, 0xA8, 0x36, 0xBE, 0xF8, 0x2F,
    0x1D, 0x1F, 0xFD, 0x25, 0x5E, 0xA1, 0x3A, 0x72, 0xAC, 0x06, 0x5C, 0xD1,
    0xAD, 0x02, 0x03, 0x01, 0x00, 0x01,
};

// keychip.ds.compute=<challenge, 7 bytes in hex>&page=<0-3>: the keychip's DS28CN01 signs the
// challenge with the secret of that page. The game checks the answer against its own table
// (Initial D: SBUU_Table.dat, +0x7f01a7; K.O. Drive's is missing from its copies, TeknoParrot's
// included): 87-byte records, the challenge then its four 20-byte answers, one per
// page, each answer's bytes shuffled in the file (the order below, found by comparing the record
// in the game's memory with the file's). The answer is taken from there. One time in ten amLib
// would send a random challenge instead (table_challenges_only removes that draw).
// amLib takes each record, at random, from the file or from a copy of a table in the game's own
// image (find_image_table): Initial D 8's redumped executable carries another cabinet's table there,
// none of its records in SBZZ_Table.dat. A challenge not in the file is looked for in that copy.
static unsigned char *g_dsTable;
static DWORD g_dsSize;
static const unsigned char *g_imageTable; // the game's copy, as long as the file's

#define DS_RECORD 87
#define TABLE_SIZE (10000 * DS_RECORD + 10000 * 32)

static const unsigned char g_dsOrder[20] = {15, 5, 13, 14, 10, 1, 2, 11, 16, 7, 4, 18, 12, 6, 3, 0, 17, 8, 19, 9};

static int ds_find(const unsigned char *table, DWORD tableSize, const unsigned char *c, int page, char *answer, size_t size)
{
    for (DWORD i = 0; table && i + DS_RECORD <= tableSize && i < 10000 * DS_RECORD; i += DS_RECORD)
        if (!memcmp(table + i, c, 7))
        {
            size_t n = 0;
            for (int k = 0; k < 20 && n + 3 < size; k++)
                n += snprintf(answer + n, size - n, "%02X", table[i + 7 + page * 20 + g_dsOrder[k]]);
            return 1;
        }
    return 0;
}

static unsigned char *image_find(unsigned char *from, unsigned char *end, const void *pattern, size_t length);
static int g_toolmode; // the keychip's toolmode (use_toolmode): no table

// Out of the table, as windowsarcadeloader's pcp.rs answers them (aderumier, GPL v3, rewritten):
// - amDongle's fixed challenge, the same in every game, in the executable with the MACs of its 4
//   pages 12 bytes after it. The game checks it as well: answered with made-up bytes, Initial D 8
//   stops on "Error 0949 Keychip Not Found" now and then, at its start;
// - the records amDongle keeps in the game's memory (the challenge, then its 4 MACs as they are),
//   the last one found in the image.
// 1 and the answer when found
static const unsigned char g_dsFixed[7] = {0x2C, 0xFE, 0xCB, 0xC7, 0x1C, 0xF1, 0xE4};

static int ds_in_image(const unsigned char *c, int page, char *answer, size_t size)
{
    unsigned char *base = (unsigned char *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    unsigned char *end = base + nt->OptionalHeader.SizeOfImage;
    static unsigned char *fixed;
    static int looked;
    if (!looked)
    {
        looked = 1;
        fixed = image_find(base, end, g_dsFixed, sizeof g_dsFixed);
        if (fixed)
            wl_log("keychip: amDongle's fixed challenge at +0x%x, its MACs after it", (unsigned)(fixed - base));
    }
    const unsigned char *mac = NULL;
    if (fixed && !memcmp(c, g_dsFixed, sizeof g_dsFixed) && fixed + 12 + 80 <= end)
        mac = fixed + 12 + page * 20;
    else
    {
        unsigned char *last = NULL;
        for (unsigned char *p = base; (p = image_find(p, end, c, 7)) != NULL; p++)
            if (p + 7 + 80 <= end)
                last = p;
        if (last)
            mac = last + 7 + page * 20;
    }
    if (!mac)
        return 0;
    size_t n = 0;
    for (int k = 0; k < 20 && n + 3 < size; k++)
        n += snprintf(answer + n, size - n, "%02X", mac[k]);
    return 1;
}

// The challenges' and the proofs' file, read at the first of either
static void ds_table_load(void)
{
    if (g_dsTable)
        return;
    wchar_t path[MAX_PATH];
    swprintf(path, MAX_PATH, L"%s%s", g_dir, g_game->table);
    wl_busy_enter();
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE)
    {
        g_dsSize = GetFileSize(f, NULL);
        g_dsTable = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, g_dsSize);
        DWORD rd = 0;
        if (!g_dsTable || !ReadFile(f, g_dsTable, g_dsSize, &rd, NULL) || rd != g_dsSize)
            g_dsSize = 0;
        CloseHandle(f);
    }
    wl_busy_leave();
}

static int ds_compute(const char *challenge, int page, char *answer, size_t size)
{
    unsigned char c[7];
    if (strlen(challenge) != 14)
        return 0;
    for (int i = 0; i < 7; i++)
    {
        unsigned v;
        if (sscanf(challenge + 2 * i, "%2x", &v) != 1)
            return 0;
        c[i] = (unsigned char)v;
    }
    ds_table_load();
    if (page < 0 || page > 3)
        page = 0;
    if (ds_find(g_dsTable, g_dsSize, c, page, answer, size))
        return 1;
    if (ds_find(g_imageTable, TABLE_SIZE, c, page, answer, size))
    {
        wl_log("keychip: challenge %s from the game's own copy of the table", challenge);
        return 1;
    }
    // In the toolmode (no table), the zeros the games running so want (made_up_answer)
    if (!g_toolmode && ds_in_image(c, page, answer, size))
    {
        wl_log("keychip: challenge %s answered from the game's image", challenge);
        return 1;
    }
    return 0;
}

// keychip.ssd.proof=<16 bytes in hex>: the second part of the same file, after the 10000 records
// above: 32-byte records, the challenge then its 16-byte answer, shuffled too
#define SSD_START (10000 * DS_RECORD)
#define SSD_RECORD 32

static const unsigned char g_ssdOrder[16] = {6, 8, 4, 12, 7, 13, 1, 10, 2, 3, 11, 14, 15, 0, 5, 9};

static int ssd_find(const unsigned char *table, DWORD tableSize, const unsigned char *c, char *answer, size_t size)
{
    for (DWORD i = SSD_START; table && i + SSD_RECORD <= tableSize; i += SSD_RECORD)
        if (!memcmp(table + i, c, 16))
        {
            size_t n = 0;
            for (int k = 0; k < 16 && n + 3 < size; k++)
                n += snprintf(answer + n, size - n, "%02X", table[i + 16 + g_ssdOrder[k]]);
            return 1;
        }
    return 0;
}

static int ssd_proof(const char *challenge, char *answer, size_t size)
{
    unsigned char c[16];
    if (strlen(challenge) != 32)
        return 0;
    for (int i = 0; i < 16; i++)
    {
        unsigned v;
        if (sscanf(challenge + 2 * i, "%2x", &v) != 1)
            return 0;
        c[i] = (unsigned char)v;
    }
    ds_table_load();
    if (ssd_find(g_dsTable, g_dsSize, c, answer, size))
        return 1;
    if (ssd_find(g_imageTable, TABLE_SIZE, c, answer, size))
    {
        wl_log("keychip: proof %s from the game's own copy of the table", challenge);
        return 1;
    }
    // Out of the table: amDongle's SSD records kept in the game's memory (the challenge, then its
    // answer as it is: windowsarcadeloader's pcp.rs), the last one found in the image. Initial D 8
    // checks those: answered with made-up bytes, it stops on error 0949
    if (!g_toolmode)
    {
        unsigned char *base = (unsigned char *)GetModuleHandleW(NULL);
        IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
        unsigned char *end = base + nt->OptionalHeader.SizeOfImage, *last = NULL;
        for (unsigned char *p = base; (p = image_find(p, end, c, 16)) != NULL; p++)
            if (p + 32 <= end)
                last = p;
        if (last)
        {
            size_t n = 0;
            for (int k = 0; k < 16 && n + 3 < size; k++)
                n += snprintf(answer + n, size - n, "%02X", last[16 + k]);
            wl_log("keychip: proof %s answered from the game's image", challenge);
            return 1;
        }
    }
    return 0;
}

// An answer to a challenge the table has not: bytes made from it, never all zero (Initial D 8 may
// stop on "Keychip Not Found", error 0949, when a random challenge is answered with zeros). In the
// toolmode, zeros: every challenge is out of a table there, and the games running so want them
// (Let's Go Safari and K.O. Drive stop on that same error 0949 with made-up bytes)
static void made_up_answer(const char *challenge, int bytes, char *answer, size_t size)
{
    if (g_toolmode)
    {
        snprintf(answer, size, "%0*d", bytes * 2, 0);
        return;
    }
    unsigned x = 0x9E3779B9u;
    for (const char *c = challenge; *c; c++)
        x = (x ^ (unsigned char)*c) * 0x01000193u;
    size_t n = 0;
    for (int k = 0; k < bytes && n + 3 < size; k++)
    {
        x ^= x << 13, x ^= x >> 17, x ^= x << 5;
        n += snprintf(answer + n, size - n, "%02X", (x >> 8) & 0xFF);
    }
}

// A path between PowerShell's single quotes: one of its own (Jeux d'arcade) would end them
static void ps_quoted(wchar_t *path, size_t size)
{
    wchar_t out[2 * MAX_PATH];
    size_t n = 0;
    for (const wchar_t *p = path; *p && n + 2 < 2 * MAX_PATH; p++)
    {
        if (*p == L'\'')
            out[n++] = *p;
        out[n++] = *p;
    }
    out[n] = 0;
    wcsncpy_s(path, size, out, _TRUNCATE);
}

// mxmaster.foreground.next=<program>: the game asks the system for the next program and quits
// (Initial D 8: 3 = its test mode, sent when Test is pressed; 1 = the game). On a cabinet mxmaster
// starts it; here a hidden helper waits for this process to end and runs the launcher again on the
// same game and log, leaving testmode.next for the test mode (read by id8_system_init).
static int g_inTestMode; // this run is the game's test mode (testmode.next or -t)

static void relaunch_after_exit(int program)
{
    // The test mode's EXIT asks for 3 as well: on a cabinet that is the system's test menu, the
    // game's test mode one of its entries, and its own EXIT starts the game. No system menu here:
    // from the test mode, the game.
    if (program == 3 && g_inTestMode)
        program = 1;
    static LONG once;
    if (InterlockedExchange(&once, 1))
        return;
    wchar_t game[2 * MAX_PATH], dll[2 * MAX_PATH], log[2 * MAX_PATH] = L"", cmd[8 * MAX_PATH];
    GetModuleFileNameW(NULL, game, MAX_PATH);
    HMODULE self = NULL;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)(void *)relaunch_after_exit, &self);
    GetModuleFileNameW(self, dll, MAX_PATH);
    wchar_t *slash = wcsrchr(dll, L'\\');
    if (!slash)
        return;
    wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - dll), L"windowsloader.exe");
    GetEnvironmentVariableW(L"WINDOWSLOADER_LOG", log, MAX_PATH);
    if (program == 3)
    {
        wchar_t marker[MAX_PATH];
        swprintf(marker, MAX_PATH, L"%stestmode.next", g_dir);
        HANDLE f = CreateFileW(marker, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        if (f != INVALID_HANDLE_VALUE)
            CloseHandle(f);
    }
    // Start-Process gets each argument quoted ('\"path\"'): the game's folder has spaces and brackets
    ps_quoted(game, 2 * MAX_PATH);
    ps_quoted(dll, 2 * MAX_PATH);
    ps_quoted(log, 2 * MAX_PATH);
    wchar_t args[2 * MAX_PATH + 64] = L"";
    if (log[0])
        swprintf(args, sizeof args / sizeof args[0], L"'--log','\\\"%s\\\"',", log);
    swprintf(cmd, sizeof cmd / sizeof cmd[0],
             L"powershell.exe -NoProfile -WindowStyle Hidden -Command \"Wait-Process -Id %lu -ErrorAction SilentlyContinue; "
             L"Start-Sleep -Seconds 2; Start-Process -FilePath '%s' -ArgumentList %s'\\\"%s\\\"'\"",
             GetCurrentProcessId(), dll, args, game);
    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi;
    // out of the launcher's job, which kills the game's children when the game quits
    if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW | CREATE_BREAKAWAY_FROM_JOB, NULL, NULL, &si, &pi) ||
        CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi))
    {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        wl_log("ringedge: next program %d: the game is started again once it quits%s", program,
               program == 3 ? ", in its test mode" : "");
    }
    else
        wl_log("ringedge: next program %d: the game could not be started again (error %lu)", program, GetLastError());
}

static int pcp_answer(const char *request, char *response, size_t size)
{
    char command[128];
    size_t n = strcspn(request, "=&");
    if (n >= sizeof command)
        n = sizeof command - 1;
    memcpy(command, request, n);
    command[n] = 0;
    char value[256];
    wl_pcp_value(request, command, value, sizeof value);
    // Initial D 7 and 8 started by the launcher: its handover below, the game started again with the
    // same settings (--set LINK and CABINET, the write folder), where the helper's launch passes the
    // log alone. Initial D 6 always takes the helper's way (relaunch_after_exit), its link's options
    // not kept across: the launcher's way is untested with it
    wchar_t agent[4] = L"";
    int byLauncher = !GetEnvironmentVariableW(L"WINDOWSLOADER_AGENT", agent, 4) || wcscmp(agent, L"1");
    if (!strcmp(command, "mxmaster.foreground.next") && value[0] >= '0' && value[0] <= '9' &&
        (!strcmp(g_game->name, "initiald8") || !strcmp(g_game->name, "initiald7") || !strcmp(g_game->name, "initiald6")) &&
        !(byLauncher && strcmp(g_game->name, "initiald6")))
        relaunch_after_exit(atoi(value));
    // The program the cabinet runs next, the game then ending itself: Initial D 7 sends
    // "mxmaster.foreground.next=3" both when Test is held in the game and at its test mode's EXIT,
    // then ExitProcess. The cabinet's gametest.bat runs the same program with -t: when the game has
    // no test program of its own, it ends with WL_EXIT_TEST_MODE (from the game) or
    // WL_EXIT_GAME_MODE (from its test mode, -t) and the launcher starts it again with or without
    // -t. Otherwise it only closes, its test menu out of reach (free play, the card stocker's cleaning)
    else if (!strcmp(command, "mxmaster.foreground.next") && value[0] >= '0' && value[0] <= '9' && !g_game->testMode)
    {
        int inTest = wcsstr(GetCommandLineW(), L" -t") != NULL;
        wl_system_exit_code(inTest ? WL_EXIT_GAME_MODE : WL_EXIT_TEST_MODE);
        wl_log("pcp: the cabinet's next program (%s): %s when this one ends", value, inTest ? "the game, started again without -t" : "the test mode, started again with -t");
    }
    // With a test program of its own (Sonic, K.O. Drive, Let's Go Safari): program 3 asked by the game
    // is that one; whatever the test program asks for as it ends (1, 3), the game comes next. The
    // launcher starts the right one; nothing to ask for in agent mode, where it starts none
    else if (!strcmp(command, "mxmaster.foreground.next") && value[0] >= '0' && value[0] <= '9')
    {
        int toGame = g_inTestProgram, toTest = !toGame && atoi(value) == 3;
        if (byLauncher) // 0: an earlier request is taken back
            wl_system_exit_code(toGame ? WL_EXIT_GAME_MODE : toTest ? WL_EXIT_TEST_MODE : 0);
        wl_log("pcp: the cabinet's next program (%s): %s", value, toGame ? "the game, when this one ends" : toTest ? "the test program, when this one ends" : "nothing done");
    }
    if (!strcmp(command, "keychip.ds.compute"))
    {
        char answer[64], page[8];
        wl_pcp_value(request, "page", page, sizeof page);
        if (!ds_compute(value, atoi(page), answer, sizeof answer))
        {
            wl_log("keychip: challenge %s neither in %S nor in the game's copy or image: made-up bytes, the game may stop on error 0949", value, g_game->table);
            made_up_answer(value, 20, answer, sizeof answer);
        }
        snprintf(response, size, "%s=%s", command, answer);
        return 1;
    }
    if (!strcmp(command, "keychip.ssd.proof"))
    {
        char answer[64];
        if (!ssd_proof(value, answer, sizeof answer))
        {
            wl_log("keychip: proof %s neither in %S nor in the game's copy or image: made-up bytes, the game may stop on error 0949", value, g_game->table);
            made_up_answer(value, 16, answer, sizeof answer);
        }
        snprintf(response, size, "%s=%s", command, answer);
        return 1;
    }
    // The network (amNetwork) and gcatcher (amGcatcher) services: "request=<operation>&..." is
    // answered "response=<operation>&result=success&<fields>"
    if (!strcmp(command, "request"))
    {
        static const struct
        {
            const char *operation, *fields;
        } ops[] = {
            {"query_nic_status", "status=1"}, // no link (Initial D: "Network error 8301", then offline)
            {"query_ip_address", "ip_address=192.168.1.4"},
            {"query_subnetmask", "subnetmask=255.255.255.0"},
            {"query_gateway", "gateway=192.168.1.1"},
            {"query_primary_dns", "primary_dns=192.168.1.1"},
            {"query_secondary_dns", "secondary_dns=0.0.0.0"},
            {"query_mac_address", "mac_address=00:D0:F1:01:02:03"},
            // gcatcher, the update server's client: nothing to fetch (+0x7eb060)
            {"isupdate", "incompatible=0&server=127.0.0.1&originalf=notavailable&originalb=notavailable&patchf=notavailable&patchb=notavailable"},
        };
        const char *fields = "";
        for (int i = 0; i < (int)(sizeof ops / sizeof ops[0]); i++)
            if (!strcmp(value, ops[i].operation))
                fields = ops[i].fields;
        // Linked, the address the game gives itself (Sega Racing Classic, which asks for it when
        // the card has its link, below): it then does not ask for another
        if (g_linkAddress[0] && !strcmp(value, "query_ip_address"))
            fields = g_linkAddress;
        // The DHCP client: Sonic & Sega All-Stars Racing (+0x4169f0) starts it (status=1) and waits
        // for its status 3, an address obtained, before it asks for the address
        static int dhcp;
        char dhcpFields[32];
        if (!strcmp(value, "update_dhcp_status"))
        {
            char status[8];
            wl_pcp_value(request, "status", status, sizeof status);
            dhcp = atoi(status) ? 3 : 0;
        }
        if (!strcmp(value, "query_nic_status") && (g_game->linkUp || g_linkAddress[0]))
            fields = "status=0";
        if (!strcmp(value, "query_dhcp_status"))
        {
            snprintf(dhcpFields, sizeof dhcpFields, "dhcp_status=%d", dhcp);
            fields = dhcpFields;
        }
        snprintf(response, size, "response=%s&result=success%s%s", value, fields[0] ? "&" : "", fields);
        return 1;
    }
    if (!strcmp(command, "keychip.appboot.gameid") || !strcmp(command, "keychip.appboot.platformid"))
    {
        snprintf(response, size, "%s=%s", command, command[16] == 'g' ? g_game->gameid : g_game->platform);
        return 1;
    }
    // SET restore=1 must not be echoed as 1 (amDongle keeps +0x3c busy). 2/3 = TdRestore success.
    if (!strcmp(command, "keychip.tracedata.restore"))
    {
        snprintf(response, size, "%s=2", command);
        return 1;
    }
    // amDongleBillingGet* reads exactly 8 hex digits (big-endian). A short decimal
    // ("1024", "0") is completed with the 0xD0 fill of the receive buffer, so the
    // billing POST reports playcnt 0xD0D0D0D0 and playlimit 0x1024D0D0.
    // amDongleBillingUpdate* (opcode bit 0x80) then dials the "port" field of the
    // answer and writes the counter there. With no port it dials 40107, which is
    // not served, and ARStepComplete dies on PCP Connect Time Out (error 949).
    // 40108 is already a PCP listener and ID8 does not use it for text.
    static char billPlaylimit[16] = "00000400"; // 1024
    // High word bit 0 is the billing type. The game's allowed-mode mask is
    // 0x02, which accepts type 0 only. Type 1 finishes the report and then fails
    // ALL.Net error 8113 (MODE).
    static char billNearfull[16] = "00000200";
    static char billPlaycount[16] = "00000000";
    char *slot = NULL;
    if (!strcmp(command, "keychip.billing.playlimit"))
        slot = billPlaylimit;
    else if (!strcmp(command, "keychip.billing.nearfull"))
        slot = billNearfull;
    else if (!strcmp(command, "keychip.billing.playcount"))
        slot = billPlaycount;
    if (slot)
    {
        if (strcmp(value, "?"))
        {
            // Kept as the 8 hex digits the reads expect: Initial D 8 counts a play with
            // "playcount=1", and a bare "1" echoed back reads as 0xD098BD04 plays:
            // ALPB_PLAY_COUNT_MANAGER takes the limit as reached and goes offline (AR_WAIT_OFFLINE)
            snprintf(slot, sizeof billPlaylimit, "%08lX", strtoul(value, NULL, 16));
            snprintf(response, size, "%s=%s&port=40108", command, slot);
        }
        else
            snprintf(response, size, "%s=%s", command, slot);
        return 1;
    }
    // The keychip's ID (its 16 characters, the PowerOn's serial its 11 first): KEYCHIP's when set
    if (!strcmp(command, "keychip.billing.keyid") && !strcmp(value, "?") && wl_keychip_long())
    {
        snprintf(response, size, "%s=%s", command, wl_keychip_long());
        return 1;
    }
    for (int i = 0; i < (int)(sizeof g_answers / sizeof g_answers[0]); i++)
        if (!strcmp(command, g_answers[i].command))
        {
            const char *v = !strcmp(value, "?") && g_answers[i].value ? g_answers[i].value : value;
            snprintf(response, size, "%s=%s%s%s", command, v, g_answers[i].fields[0] ? "&" : "", g_answers[i].fields);
            return 1;
        }
    // An unknown command: its own words back, the log shows it
    snprintf(response, size, "%s=%s", command, value);
    return 1;
}

// ------------------------------------------------------------------------------

// ------------------------------------------------------------------------------
// K.O. Drive's copies have no keychip table (fs\table is empty, TeknoParrot's included). Its
// amDongleSetAuthConfig (+0x7a4da0) takes the path "toolmode", Sega's own way to run without one:
// the game's pointer to the table's path is moved to that word, both found in its image.
// ------------------------------------------------------------------------------

static unsigned char *image_find(unsigned char *from, unsigned char *end, const void *pattern, size_t length)
{
    for (unsigned char *p = from; p + length <= end; p++)
        if (*p == *(const unsigned char *)pattern && !memcmp(p, pattern, length))
            return p;
    return NULL;
}

static void use_toolmode(void)
{
    unsigned char *base = (unsigned char *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    unsigned char *end = base + nt->OptionalHeader.SizeOfImage;
    char table[MAX_PATH];
    WideCharToMultiByte(CP_ACP, 0, g_game->table, -1, table, sizeof table, NULL, NULL);
    unsigned char *path = image_find(base, end, table, strlen(table) + 1);
    unsigned char *word = image_find(base, end, "toolmode", 9);
    // Let's Go Safari builds the path, sprintf(path, "%s\\%s_Table.dat", folder, gameid): the
    // format pushed is replaced by that word, which the call then copies as the path
    static const char format[] = "%s\\%s_Table.dat";
    unsigned char *fmt = path ? NULL : image_find(base, end, format, sizeof format);
    if (fmt && word)
    {
        unsigned char push[5] = {0x68};
        DWORD fmtVa = (DWORD)(ULONG_PTR)fmt, wordVa = (DWORD)(ULONG_PTR)word;
        memcpy(push + 1, &fmtVa, 4);
        unsigned char *at = image_find(base, end, push, 5);
        if (at)
        {
            wl_patch_code(at + 1, &fmtVa, &wordVa, 4, "the keychip's table replaced by its toolmode");
            return;
        }
    }
    if (!path || !word)
    {
        wl_log("keychip: no table, and the game has not the toolmode way: it will stop on error 0949");
        return;
    }
    // mov dword ptr [variable], path
    DWORD pathVa = (DWORD)(ULONG_PTR)path, wordVa = (DWORD)(ULONG_PTR)word;
    unsigned char *at = base;
    while ((at = image_find(at, end, &pathVa, 4)) != NULL)
    {
        if (at - 6 >= base && at[-6] == 0xC7 && at[-5] == 0x05)
        {
            wl_patch_code(at, &pathVa, &wordVa, 4, "the keychip's table replaced by its toolmode");
            return;
        }
        at++;
    }
    wl_log("keychip: no table, and the game's reference to it not found: it will stop on error 0949");
}

// ------------------------------------------------------------------------------
// amLib's keychip check (Initial D 8: +0x96c0ef and +0x96c171) draws its challenge one time in
// ten at random (rand % 10 == 0, from the time and the performance counter), the others from the
// table. The table's challenges pass; after a random one, though the answer itself is not compared,
// Initial D 8 stops on error 0949 "Keychip Not Found" (or crashes building that screen). Both
// draws, the DS28CN01's (keychip.ds.compute) and the SSD's (keychip.ssd.proof), made to always take
// the table: their "jne" past the random fill becomes a "jmp".
// ------------------------------------------------------------------------------

static void table_challenges_only(void)
{
    unsigned char *base = (unsigned char *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    unsigned char *end = base + nt->OptionalHeader.SizeOfImage;
    // xor edx, edx; mov ecx, 10; div ecx; test edx, edx; jne <table>; mov edx, [amLib's state]
    static const unsigned char draw[] = {0x33, 0xD2, 0xB9, 0x0A, 0x00, 0x00, 0x00, 0xF7, 0xF1, 0x85, 0xD2, 0x75};
    int done = 0;
    for (unsigned char *at = base; (at = image_find(at, end - sizeof draw - 3, draw, sizeof draw)) != NULL; at++)
    {
        unsigned char *jne = at + sizeof draw - 1;
        static const unsigned char jneOp = 0x75, jmpOp = 0xEB;
        if (at[-5] == 0xE8 && jne[2] == 0x8B && jne[3] == 0x15)
            done += wl_patch_code(jne, &jneOp, &jmpOp, 1, "the keychip's challenge always from its table, never a random one");
    }
    if (!done)
        wl_log("keychip: amLib's random challenge not found: one start in ten may stop on error 0949");
}

// amLib's copy of the table in the game's image: the SSD records' loader (Initial D 8: +0x967346)
// adds the start of that part, 10000 * 87, then takes the record from that copy at
// lea edx, [edi + <copy>]
static void find_image_table(void)
{
    unsigned char *base = (unsigned char *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    unsigned char *end = base + nt->OptionalHeader.SizeOfImage;
    static const unsigned char addSsd[] = {0x81, 0xC1, 0x70, 0x46, 0x0D, 0x00}; // add ecx, 870000
    unsigned char *at = image_find(base, end, addSsd, sizeof addSsd);
    for (unsigned char *p = at; p && p < at + 64 && p + 6 <= end; p++)
        if (p[0] == 0x8D && p[1] == 0x97)
        {
            DWORD va;
            memcpy(&va, p + 2, 4);
            unsigned char *copy = (unsigned char *)(ULONG_PTR)va;
            if (copy >= base && copy + TABLE_SIZE <= end)
            {
                g_imageTable = copy;
                wl_log("keychip: the game's own copy of the table at +0x%x", (unsigned)(copy - base));
            }
            return;
        }
}

// Initial D 7 and 8 share amLib, ALL.Net's auth library and alpb (the same code, other addresses):
// each game's addresses (RVAs) of what the hooks below take. Initial D 7's found from Initial D 8's
// by their code (the first instructions, absolute addresses masked) and the globals they use.
struct IdAddrs
{
    const char *tag; // the log's prefix
    DWORD nearRead, dongle, nearCheck, playCheck, pubkey, cacert, getTrace, putTrace, putDone;
    DWORD sysInit, skipRestore, battery, lanStatus, lanResult, nicIp, nicGw, nicDns;
    DWORD authDispatch, authClient, offlineCause, setHostIp, udbQueue, udbWrap, initNetConfig;
    DWORD shutFirst, shutLoop;
    DWORD authRoot, cfgRoot, reports, gate, nearCb, dongleCb, flags, cd8, http, mgr, mode;
    DWORD printfAt, netLog;
    unsigned char ready, ready2; // the network object's "store network up" flag, and ID8's second one (0: none)
};
static const IdAddrs g_id8Addrs = {"initiald8", 0x9e5d30, 0x9e5dc0, 0x9e9510, 0x9e9480, 0x9e5e60, 0x9e5f00, 0x9ec730, 0x9e5480,
                                   0x9e50a0, 0x2a5990, 0x9ea350, 0x9e9eb0, 0x9569d0, 0x956a30, 0x961030, 0x961090, 0x9610f0,
                                   0x956660, 0x95a450, 0x9d40e0, 0x9d3d90, 0x29ad70, 0x29afb0, 0x4f9960, 0x3a57f0, 0x3a590b,
                                   0x170d874, 0x170d870, 0x172E2B0, 0x172DD34, 0x172d730, 0x172d734, 0xfa8ce8, 0xfa8cd8,
                                   0x180c268, 0xfa730c, 0xF97CD4, 0x7850, 0x67ba40, 0x15, 0x10};
static const IdAddrs g_id7Addrs = {"initiald7", 0x8ca6c0, 0x8ca750, 0x8cdea0, 0x8cde10, 0x8ca7f0, 0x8ca890, 0x8d10c0, 0x8c9e10,
                                   0x8c9a30, 0x27cd50, 0x8cece0, 0x8ce840, 0x86cdf0, 0x86ce50, 0x81f140, 0x81f1a0, 0x81f200,
                                   0x86ca80, 0x870870, 0x8b8a70, 0x8b8720, 0x272d60, 0x272fa0, 0, 0x35a350, 0x35a46b,
                                   0x14653ac, 0x14653a8, 0x146b3c0, 0x146ae44, 0x146a840, 0x146a844, 0xcf2a28, 0xcf2a18,
                                   0x1549388, 0, 0, 0x7630, 0x5d95e0, 0x14, 0};
// Initial D 6: an older ALL.Net auth library (no auth dispatcher or HTTP client init of the same
// code): those hooks left out (0); its CheckBattery found by its caller (+0x847BDC)
static const IdAddrs g_id6Addrs = {"initiald6", 0x8403e0, 0x840470, 0x843b50, 0x843ac0, 0x840510, 0x8405b0, 0x846ca0, 0x83fb30,
                                   0x83f750, 0x264340, 0x844930, 0x8444f0, 0x82d620, 0x82d680, 0x7e83f0, 0x7e8450, 0x7e84b0,
                                   0, 0, 0, 0, 0x25a4a0, 0x25a6e0, 0, 0x33c250, 0x33c36b,
                                   0, 0, 0, 0, 0x13e9fa0, 0x13e9fa4, 0xc6cb64, 0xc6cb54,
                                   0, 0, 0, 0x75e0, 0x5a8030, 0x14, 0};
static const IdAddrs *A = &g_id8Addrs;

// Initial D 8's alpb asks the keychip for the billing RSA public key (keychip.billing.signaturepubkey).
// amLib's answer bag is only 256 bytes, so the hex of a 1024-bit key never fits; the request then fails
// with -5 / ALL.Net error 949. The key is written straight into the buffer BillingGetSignaturePubKey
// (+0x9e5e60) would have filled from that answer.
typedef int(__fastcall *Id8BillingPubKey)(void *self, void *edx, void *buf, int *size);
static Id8BillingPubKey oId8BillingPubKey;
static int __fastcall id8_billing_pubkey(void *self, void *edx, void *buf, int *size)
{
    (void)self;
    (void)edx;
    if (buf)
        memcpy(buf, g_billingPubKey, sizeof g_billingPubKey);
    if (size)
        *size = (int)sizeof g_billingPubKey;
    return 0; // done at once: the poll then sees an idle net and SAMA init continues
}

// CreateCacert (+0x9e26e0) writes this buffer through a base64 BIO between
// -----BEGIN/END CERTIFICATE-----. The bytes are the DummyCA DER (fits the
// 1024-byte keychip buffer at +0x5e8). PEM text is encoded a second time and
// X509_STORE_load_locations fails, which ARStepConnect reports as -16.
static const unsigned char g_billingCaDer[] = {
    0x30,0x82,0x03,0x3b,0x30,0x82,0x02,0x23,0xa0,0x03,0x02,0x01,0x02,0x02,0x14,0x74,
    0xfc,0xcb,0x93,0xc2,0xca,0x2f,0x1a,0x18,0xfe,0x87,0x29,0x21,0x69,0xe8,0x29,0xd1,
    0x70,0xbe,0x34,0x30,0x0d,0x06,0x09,0x2a,0x86,0x48,0x86,0xf7,0x0d,0x01,0x01,0x05,
    0x05,0x00,0x30,0x25,0x31,0x10,0x30,0x0e,0x06,0x03,0x55,0x04,0x03,0x0c,0x07,0x44,
    0x75,0x6d,0x6d,0x79,0x43,0x41,0x31,0x11,0x30,0x0f,0x06,0x03,0x55,0x04,0x0a,0x0c,
    0x08,0x44,0x75,0x6d,0x6d,0x79,0x50,0x4b,0x49,0x30,0x1e,0x17,0x0d,0x31,0x30,0x30,
    0x31,0x30,0x31,0x30,0x30,0x30,0x30,0x30,0x30,0x5a,0x17,0x0d,0x33,0x37,0x31,0x32,
    0x33,0x31,0x32,0x33,0x35,0x39,0x35,0x39,0x5a,0x30,0x25,0x31,0x10,0x30,0x0e,0x06,
    0x03,0x55,0x04,0x03,0x0c,0x07,0x44,0x75,0x6d,0x6d,0x79,0x43,0x41,0x31,0x11,0x30,
    0x0f,0x06,0x03,0x55,0x04,0x0a,0x0c,0x08,0x44,0x75,0x6d,0x6d,0x79,0x50,0x4b,0x49,
    0x30,0x82,0x01,0x22,0x30,0x0d,0x06,0x09,0x2a,0x86,0x48,0x86,0xf7,0x0d,0x01,0x01,
    0x01,0x05,0x00,0x03,0x82,0x01,0x0f,0x00,0x30,0x82,0x01,0x0a,0x02,0x82,0x01,0x01,
    0x00,0xd5,0xb3,0xf1,0xf1,0x2b,0x3d,0xae,0xb3,0x49,0x93,0x56,0xbd,0x9a,0x11,0xf0,
    0x3c,0x2a,0x8e,0x91,0xe9,0x02,0x5f,0x5c,0xf9,0x76,0xa4,0xaf,0x55,0x3c,0x02,0x0d,
    0x34,0x77,0xa1,0x89,0xeb,0xdb,0xd0,0x68,0x73,0xcf,0x1f,0x28,0x0e,0xb8,0x5e,0x08,
    0xf0,0x22,0xb5,0x70,0x15,0xf4,0xab,0xd7,0x77,0x2b,0x78,0x97,0xe5,0x01,0xb3,0x38,
    0xdc,0xc0,0x3a,0xe9,0xcb,0xc3,0x62,0x93,0xa1,0xcc,0x3e,0xd7,0x47,0x70,0x44,0x64,
    0x11,0x7f,0x4e,0x1f,0xe3,0x77,0xc3,0x91,0x6b,0xda,0xda,0x59,0x9d,0xa2,0x59,0x17,
    0x83,0x4b,0x38,0x37,0xfe,0x8f,0xb0,0x02,0xaf,0xbf,0x44,0xf0,0x11,0x6d,0xf0,0x35,
    0xa9,0x64,0x61,0xe0,0xa7,0x8c,0x36,0x93,0x53,0x33,0xe1,0xaf,0xd8,0x3e,0xa5,0xb5,
    0xcf,0x8e,0x63,0xf3,0x09,0x90,0xe9,0xe9,0x0a,0x8e,0x2d,0x88,0xdd,0xd2,0x20,0xcc,
    0xc3,0xe6,0xf6,0x90,0x59,0x11,0x40,0x95,0x52,0x42,0x68,0x4a,0x93,0x74,0x08,0x2c,
    0x8a,0xb1,0xd4,0x5c,0x66,0x3c,0x60,0x55,0x38,0x03,0xd5,0x18,0x3b,0x93,0x3f,0xd9,
    0xc7,0x0e,0xdb,0xa7,0x2e,0xcd,0x54,0xe9,0x85,0x37,0xc7,0x72,0xed,0xfa,0x67,0xf6,
    0xaa,0xbe,0x56,0x86,0x72,0x67,0xbf,0x30,0x80,0xea,0x70,0xc1,0xa6,0xbd,0x14,0x73,
    0x1f,0x6e,0x3b,0xa2,0x55,0x13,0xe9,0x29,0x04,0xab,0x19,0x68,0x41,0x15,0x9e,0x02,
    0xf9,0x16,0x71,0x5a,0x5a,0x09,0xc6,0x25,0x1c,0x8b,0xe2,0x6b,0x29,0xf2,0x4c,0xa5,
    0x93,0xfd,0xcf,0xa1,0x1c,0xf0,0xc2,0xc5,0x91,0x9c,0x3f,0x9a,0x48,0x7d,0x03,0xb6,
    0x5d,0x02,0x03,0x01,0x00,0x01,0xa3,0x63,0x30,0x61,0x30,0x0f,0x06,0x03,0x55,0x1d,
    0x13,0x01,0x01,0xff,0x04,0x05,0x30,0x03,0x01,0x01,0xff,0x30,0x0e,0x06,0x03,0x55,
    0x1d,0x0f,0x01,0x01,0xff,0x04,0x04,0x03,0x02,0x01,0x06,0x30,0x1d,0x06,0x03,0x55,
    0x1d,0x0e,0x04,0x16,0x04,0x14,0xa4,0x11,0xcb,0xcb,0x4a,0x6c,0x8c,0x5c,0xc7,0xa3,
    0x7a,0xe6,0x99,0xc8,0x43,0xcc,0x0b,0x33,0xa2,0xa4,0x30,0x1f,0x06,0x03,0x55,0x1d,
    0x23,0x04,0x18,0x30,0x16,0x80,0x14,0xa4,0x11,0xcb,0xcb,0x4a,0x6c,0x8c,0x5c,0xc7,
    0xa3,0x7a,0xe6,0x99,0xc8,0x43,0xcc,0x0b,0x33,0xa2,0xa4,0x30,0x0d,0x06,0x09,0x2a,
    0x86,0x48,0x86,0xf7,0x0d,0x01,0x01,0x05,0x05,0x00,0x03,0x82,0x01,0x01,0x00,0x1c,
    0x1d,0x11,0x22,0x07,0xf5,0x5b,0xe9,0xa1,0x2c,0x36,0xa5,0x7b,0x2b,0x60,0xd7,0x49,
    0x4a,0x10,0x60,0x5e,0x43,0x4f,0xdd,0xc9,0x80,0x37,0x5e,0x70,0x0e,0x85,0x49,0xe4,
    0xbf,0xa2,0x3b,0x67,0x91,0x95,0xfb,0xc4,0x32,0x83,0x76,0xba,0x44,0xd2,0xc1,0xbb,
    0x5d,0x4e,0x91,0xc4,0x9e,0x7d,0x72,0xa1,0xbf,0xa7,0x1d,0xe6,0x82,0x77,0xa4,0xbf,
    0x64,0x5a,0xe0,0x1e,0x73,0x25,0xee,0x23,0x1e,0xf5,0xa9,0x58,0x05,0xc6,0xe1,0x09,
    0x58,0x12,0x4e,0x68,0x7d,0x7f,0xe9,0x09,0x82,0x00,0x33,0xed,0x14,0xef,0xe5,0xd4,
    0x9f,0x73,0x35,0x4b,0x95,0xe8,0x5e,0x3d,0x03,0x3b,0x1c,0x8c,0xdd,0xac,0x7d,0x98,
    0x02,0x21,0x80,0x5f,0xf6,0x8b,0x0d,0x96,0x8c,0x54,0xd1,0x6d,0xbc,0x9e,0x29,0x67,
    0xf9,0xa0,0x0c,0x7e,0x07,0x05,0x82,0xc4,0x78,0xf2,0x68,0xdd,0x04,0x99,0xc2,0x0c,
    0xc1,0x8b,0x02,0x9e,0x50,0x21,0x8b,0xa6,0x64,0x1c,0x85,0xc8,0xed,0x12,0xa6,0x4f,
    0xfc,0x66,0x2a,0xc2,0x71,0x84,0x44,0x3f,0x47,0x91,0x20,0xe0,0x84,0xa7,0x89,0x05,
    0x52,0xdb,0x5e,0x7d,0x97,0x9c,0x4f,0x36,0xb6,0x06,0x9f,0x60,0xdb,0xc4,0x88,0x3a,
    0x3b,0x50,0xa3,0xab,0x7c,0xae,0xe8,0x63,0x72,0xdb,0xed,0x36,0xe2,0x27,0x77,0x5b,
    0x3a,0x7e,0x04,0xba,0x97,0x0f,0xfa,0x22,0x01,0x76,0x52,0xc5,0x1c,0xc0,0x60,0x73,
    0xe7,0x6c,0x35,0x8d,0x14,0xe5,0x97,0x4b,0x91,0x27,0x87,0xe8,0x68,0xa8,0xb6,0xe3,
    0x4f,0x86,0xdf,0x1d,0x49,0xc3,0x09,0x4e,0x1e,0xad,0x16,0xb9,0xd5,0x60,0x6c,
};

typedef int(__fastcall *Id8BillingCaCert)(void *self, void *edx, void *buf, int *size);
static Id8BillingCaCert oId8BillingCaCert;
static int __fastcall id8_billing_cacert(void *self, void *edx, void *buf, int *size)
{
    (void)self;
    (void)edx;
    if (buf)
        memcpy(buf, g_billingCaDer, sizeof g_billingCaDer);
    if (size)
        *size = (int)sizeof g_billingCaDer;
    return 0;
}

// GetTraceData (+0x9ec730): stdcall(out, out2). The emulated keychip has no play-history blob (its
// poll answers -1: error 949). An empty success (*out=0) is a fresh cabinet's, after which the
// game's own AR schedule (WaitStart) advances by itself.
typedef int(__stdcall *Id8GetTraceData)(int *out, int *out2);
static Id8GetTraceData oId8GetTraceData;
static int __stdcall id8_get_trace_data(int *out, int *out2)
{
    if (out)
        *out = 0;
    if (out2)
        *out2 = 0;
    return 0;
}

// BillingPutTraceDataNb (+0x9e5480) + done poll (+0x9e50a0): the PCP keychip never completes
// amDongle's put (TraceLog retries forever). Answered as done, so that the game's own AR state
// machine runs.
typedef int(__fastcall *Id8PutTraceData)(void *self, void *edx, void *trace);
static Id8PutTraceData oId8PutTraceData;
static int __fastcall id8_put_trace_data(void *self, void *edx, void *trace)
{
    (void)self;
    (void)edx;
    (void)trace;
    return 0;
}

typedef int(__cdecl *Id8PutTraceDone)(void);
static Id8PutTraceDone oId8PutTraceDone;
static int __cdecl id8_put_trace_done(void)
{
    return 0;
}

// Nearfull/playlimit check (+0x9e9510 / +0x9e9480). Return -7 is a bad signature
// decode or a hash mismatch. The value is the server's counter; the chip word is
// what the keychip currently holds.
typedef int(__thiscall *Id8SamaCheck)(void *self, int value, const char *sig, int len);
static Id8SamaCheck oId8NearCheck, oId8PlayCheck;
static int sama_check(const char *which, Id8SamaCheck orig, void *self, int value, const char *sig, int len)
{
    unsigned chipNear = 0, chipPlay = 0;
    char serial[12] = {0};
    char pref[33] = {0};
    if (self && !IsBadReadPtr(self, 0x5e0))
    {
        chipPlay = *(unsigned *)((unsigned char *)self + 0x5c0);
        chipNear = *(unsigned *)((unsigned char *)self + 0x5cc);
        memcpy(serial, (unsigned char *)self + 0x49c, 11);
    }
    if (sig && len > 0 && !IsBadReadPtr(sig, len > 32 ? 32 : len))
        memcpy(pref, sig, len > 32 ? 32 : len);
    int r = orig(self, value, sig, len);
    wl_log("initiald8: %s check value=%u chipPlay=%u chipNear=%u serial=%.11s sig=%.32s len=%d -> %d", which, (unsigned)value,
           chipPlay, chipNear, serial, pref, len, r);
    return r;
}
static int __cdecl id8_near_body(void *self, int value, const char *sig, int len)
{
    return sama_check("nearfull", oId8NearCheck, self, value, sig, len);
}
static int __cdecl id8_play_body(void *self, int value, const char *sig, int len)
{
    return sama_check("playlimit", oId8PlayCheck, self, value, sig, len);
}
#ifndef _WIN64 // the RingEdge games are 32-bit: their naked thiscall stubs and hooks
// The game calls these as thiscall (ecx = object, callee pops 12). A free
// function cannot be __thiscall in this build.
static void __declspec(naked) id8_near_check(void)
{
    __asm {
        push ebp
        mov ebp, esp
        push dword ptr [ebp + 16]
        push dword ptr [ebp + 12]
        push dword ptr [ebp + 8]
        push ecx
        call id8_near_body
        add esp, 16
        pop ebp
        ret 12
    }
}
typedef int(__thiscall *Id8NearRead)(void *self, unsigned *out);
static Id8NearRead oId8NearRead;
static int __cdecl id8_near_read_body(void *self, unsigned *out)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    void *cb = *(void **)(exe + A->nearCb);
    unsigned expect = 0;
    if (self && !IsBadReadPtr((unsigned char *)self + 0x5c8, 4))
        expect = *(unsigned *)((unsigned char *)self + 0x5c8);
    int r = oId8NearRead(self, out);
    unsigned got = (out && !IsBadReadPtr(out, 4)) ? *out : 0;
    // A queued read returns 0 before the text answer is parsed. The init read's
    // output is still the 0xFFFFFFFF sentinel, and treating that as the counter
    // latches billing type 1. The later compare still has 0 until the keychip
    // line is stored. Keep polling in both cases.
    if (r == 0 && (got != expect || got == 0xFFFFFFFFu))
    {
        wl_log("initiald8: nearRead hold cb=%p expect=%u got=%u", cb, expect, got);
        return 1;
    }
    if (r != 1)
    {
        unsigned char mode = exe && A->mode ? exe[A->mode] : 0;
        wl_log("initiald8: nearRead cb=%p -> %d expect=%u got=%u mode=%u", cb, r, expect, got, mode);
    }
    return r;
}
static void __declspec(naked) id8_near_read(void)
{
    __asm {
        push ebp
        mov ebp, esp
        push dword ptr [ebp + 8]
        push ecx
        call id8_near_read_body
        add esp, 8
        pop ebp
        ret 4
    }
}

typedef int(__thiscall *Id8DongleCheck)(void *self, void *a, void *b);
static Id8DongleCheck oId8DongleCheck;
static int __cdecl id8_dongle_body(void *self, void *a, void *b)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    void *cb = *(void **)(exe + A->dongleCb);
    int r = oId8DongleCheck(self, a, b);
    unsigned char ba[8] = {0}, bb[8] = {0};
    if (a && !IsBadReadPtr(a, 8))
        memcpy(ba, a, 8);
    if (b && !IsBadReadPtr(b, 8))
        memcpy(bb, b, 8);
    wl_log("initiald8: dongleCheck cb=%p -> %d a=%02x%02x%02x%02x%02x%02x%02x%02x b=%02x%02x%02x%02x%02x%02x%02x%02x", cb, r,
           ba[0], ba[1], ba[2], ba[3], ba[4], ba[5], ba[6], ba[7], bb[0], bb[1], bb[2], bb[3], bb[4], bb[5], bb[6], bb[7]);
    return r;
}
static void __declspec(naked) id8_dongle_check(void)
{
    __asm {
        push ebp
        mov ebp, esp
        push dword ptr [ebp + 12]
        push dword ptr [ebp + 8]
        push ecx
        call id8_dongle_body
        add esp, 12
        pop ebp
        ret 8
    }
}

static void __declspec(naked) id8_play_check(void)
{
    __asm {
        push ebp
        mov ebp, esp
        push dword ptr [ebp + 16]
        push dword ptr [ebp + 12]
        push dword ptr [ebp + 8]
        push ecx
        call id8_play_body
        add esp, 16
        pop ebp
        ret 12
    }
}
#endif

static void id8_billing_pubkey_hook(void)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
#ifndef _WIN64
    unsigned char *nr = exe + A->nearRead;
    if (nr[0] == 0x56 && nr[1] == 0x57 && nr[2] == 0x8B)
        wl_hook_code(nr, (void *)id8_near_read, (void **)&oId8NearRead, "Initial D 8 nearfull read-back");
    unsigned char *dg = exe + A->dongle;
    if (dg[0] == 0x53 && dg[1] == 0x8B && dg[2] == 0x5C)
        wl_hook_code(dg, (void *)id8_dongle_check, (void **)&oId8DongleCheck, "Initial D 8 dongle signature check");
    unsigned char *nf = exe + A->nearCheck;
    if (nf[0] == 0x8B && nf[1] == 0x44 && nf[2] == 0x24)
        wl_hook_code(nf, (void *)id8_near_check, (void **)&oId8NearCheck, "Initial D 8 nearfull signature check");
    unsigned char *pl = exe + A->playCheck;
    if (pl[0] == 0x8B && pl[1] == 0x44 && pl[2] == 0x24)
        wl_hook_code(pl, (void *)id8_play_check, (void **)&oId8PlayCheck, "Initial D 8 playlimit signature check");
#endif
    unsigned char *at = exe + A->pubkey;
    if (at[0] == 0x53 && at[1] == 0x8B && at[2] == 0x5C)
        wl_hook_code(at, (void *)id8_billing_pubkey, (void **)&oId8BillingPubKey, "Initial D 8's billing signature public key");
    unsigned char *ca = exe + A->cacert;
    if (ca[0] == 0x53 && ca[1] == 0x8B && ca[2] == 0x5C)
        wl_hook_code(ca, (void *)id8_billing_cacert, (void **)&oId8BillingCaCert,
                     "Initial D 8's billing CA certificate (+0x9e5f00)");
    unsigned char *td = exe + A->getTrace;
    if (td[0] == 0x8B && td[1] == 0x54)
        wl_hook_code(td, (void *)id8_get_trace_data, (void **)&oId8GetTraceData,
                     "Initial D 8 billing GetTraceData (+0x9ec730)");
    unsigned char *pt = exe + A->putTrace;
    if (pt[0] == 0x53 && pt[1] == 0x56)
        wl_hook_code(pt, (void *)id8_put_trace_data, (void **)&oId8PutTraceData,
                     "Initial D 8 billing PutTraceDataNb (+0x9e5480)");
    unsigned char *pd = exe + A->putDone;
    if (pd[0] == 0xFF && pd[1] == 0x15)
        wl_hook_code(pd, (void *)id8_put_trace_done, (void **)&oId8PutTraceDone,
                     "Initial D 8 billing PutTrace done poll (+0x9e50a0)");
}

// ALPB_TRACE_LOG_MANAGER::Initialize compares property is_restored to "0"; equal means Start
// RestoreTraceLog (BillingTdRestore via keychip). On a fake keychip that restore never finishes
// (amDongle +0x3c stays busy) and the game sticks on INITIALIZING ACCOUNT. Returning non-zero
// takes Skip RestoreTraceLog: a private title server has nothing to restore.
typedef int(__fastcall *Id8SkipRestoreCheck)(void *self, void *edx);
static Id8SkipRestoreCheck oId8SkipRestoreCheck;
static int __fastcall id8_skip_restore_check(void *self, void *edx)
{
    (void)self;
    (void)edx;
    return 1;
}

// After Skip, Initialize still runs CheckBattery (+0x9e9eb0) through a keychip vtable slot that
// returns -3 here; that yields error 800. Report a healthy pack (*out=0) and succeed.
typedef int(__fastcall *Id8CheckBattery)(void *self, void *edx, int *out);
static Id8CheckBattery oId8CheckBattery;
static int __fastcall id8_check_battery(void *self, void *edx, int *out)
{
    (void)self;
    (void)edx;
    if (out)
        *out = 0;
    return 0;
}

// Test mode hang. Pressing Test ends the game sequence first ("user-terminate"), and the network
// shutdown (+0x3a57c0) waits for the HTTP library's pending transfers, at most 5 s by design
// (constant at +0xb4fc98). The game swaps _difftime32's arguments (start - now, never above 5), so
// the wait only ends once every transfer is done: one never answered here and the game hangs on
// "Entering test mode, please wait". Pushing them in the right order gives back the 5 s limit.
static void id8_net_shutdown_timeout(void)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    static const unsigned char first[2] = {0x50, 0x57}, firstFix[2] = {0x57, 0x50}; // push eax; push edi
    static const unsigned char loop[2] = {0x50, 0x51}, loopFix[2] = {0x51, 0x50};   // push eax; push ecx
    wl_patch_code(exe + A->shutFirst, first, firstFix, 2, "Initial D 8 network shutdown: 5 s limit (first check)");
    wl_patch_code(exe + A->shutLoop, loop, loopFix, 2, "Initial D 8 network shutdown: 5 s limit (loop)");
}

// Test mode boot. The system object (+0xfa8068) has a test mode flag at +4: its init (+0x2a5990)
// then takes the test mode path (no network...) and seqStartup (+0x41e340) opens seqTestmode instead
// of the game. On a cabinet the system relaunches the game for its test mode after
// "mxmaster.foreground.next=3"; here a file testmode.next beside the game asks for it.
typedef int(__fastcall *Id8SystemInit)(unsigned char *self, void *edx);
static Id8SystemInit oId8SystemInit;
static int __fastcall id8_system_init(unsigned char *self, void *edx)
{
    wchar_t path[MAX_PATH];
    swprintf(path, MAX_PATH, L"%stestmode.next", g_dir);
    if (self && GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES)
    {
        DeleteFileW(path);
        self[4] = 1;
        wl_log("%s: started in test mode (testmode.next)", A->tag);
    }
    // -t on the command line sets the same flag (+0x67A69A on Initial D 7)
    int r = oId8SystemInit(self, edx);
    if (self && self[4])
        g_inTestMode = 1;
    return r;
}


// Initial D 6's store network status (+0x33F1F0, thiscall on the network object, the one at
// +0xC6CB64): it sets the network icons from the object's flags (+0x14, !+4, +9, +0xA, +8, +B, +C, +D)
// and the busy check (+0x33EA70). Nothing of Initial D 6 keeps them up as the auth dispatcher hook does
// on 7 and 8 (they fall back once the accounting has run: all icons barred, the game's database
// offline): they are set before each of its looks.
static void id8_seed_userdb_ready_flags(unsigned char *exe);
typedef void(__fastcall *Id6NetStatus)(unsigned char *self, void *edx);
static Id6NetStatus oId6NetStatus;
static void __fastcall id6_net_status(unsigned char *self, void *edx)
{
    // once its ALL.Net auth is done (phases 11..15 of the auth object at +0x13E53E0)
    int *auth = *(int **)((unsigned char *)GetModuleHandleW(NULL) + 0x13e53e0);
    if (auth && !IsBadReadPtr(auth, 4) && auth[0] >= 11 && auth[0] <= 15)
    {
        id8_seed_userdb_ready_flags((unsigned char *)GetModuleHandleW(NULL));
        if (self && !IsBadWritePtr(self, 0x20))
            self[0xa] = 1;
    }
    oId6NetStatus(self, edx);
}

static void id6_net_status_hook(void)
{
    unsigned char *ns = (unsigned char *)GetModuleHandleW(NULL) + 0x33f1f0;
    if (ns[0] == 0xA1)
        wl_hook_code(ns, (void *)id6_net_status, (void **)&oId6NetStatus, "Initial D 6's store network status (its icons)");
    else
        wl_log("initiald6: the store network status not found: its icons may stay barred");
}

static void id8_skip_restore_hook(void)
{
    unsigned char *init = (unsigned char *)GetModuleHandleW(NULL) + A->sysInit;
    if (init[0] == 0x6A && init[1] == 0xFF)
        wl_hook_code(init, (void *)id8_system_init, (void **)&oId8SystemInit, "Initial D 8 system init (test mode boot)");
    unsigned char *at = (unsigned char *)GetModuleHandleW(NULL) + A->skipRestore;
    if (at[0] == 0x83 && at[1] == 0xEC)
        wl_hook_code(at, (void *)id8_skip_restore_check, (void **)&oId8SkipRestoreCheck,
                     "Initial D 8 Skip RestoreTraceLog (is_restored check)");
    unsigned char *bat = (unsigned char *)GetModuleHandleW(NULL) + A->battery;
    if (bat[0] == 0x83 && bat[1] == 0xEC)
        wl_hook_code(bat, (void *)id8_check_battery, (void **)&oId8CheckBattery, "Initial D 8 CheckBattery");
}

// ALL.Net LINK_UP (+0x954b50) waits for the LAN check object (+0x9569d0 / +0x956a30): status 3 and
// result code 1. On a fake NIC the DHCP poller (+0x956e80) either stays at status 2 or finishes with
// code 10 (from amNetwork's "config ready" = 2), so auth times out on error 8006 and never reaches
// PowerOn: the ALL.Net icon stays grey. The check's success is forced so the title phase can run.
typedef int(__cdecl *Id8LanCheckStatus)(int *index, int *status);
typedef int(__cdecl *Id8LanCheckResult)(int index, int *result);
static Id8LanCheckStatus oId8LanCheckStatus;
static Id8LanCheckResult oId8LanCheckResult;
static int __cdecl id8_lan_check_status(int *index, int *status)
{
    int r = oId8LanCheckStatus(index, status);
    if (status)
        *status = 3;
    return r;
}
static int __cdecl id8_lan_check_result(int index, int *result)
{
    int r = oId8LanCheckResult(index, result);
    if (result)
        *result = 1;
    return r;
}
static void id8_lan_check_hook(void)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    unsigned char *st = exe + A->lanStatus, *rs = exe + A->lanResult;
    if (st[0] == 0x56 && st[1] == 0x8B)
        wl_hook_code(st, (void *)id8_lan_check_status, (void **)&oId8LanCheckStatus,
                     "Initial D 8's ALL.Net LAN check status (+0x9569d0)");
    if (rs[0] == 0x56 && rs[1] == 0x8B)
        wl_hook_code(rs, (void *)id8_lan_check_result, (void **)&oId8LanCheckResult,
                     "Initial D 8's ALL.Net LAN check result (+0x956a30)");
}

// After LINK_UP, ALL.Net walks IP_ADDRESS, GATEWAY, DNS_LAN... to AUTH_INIT. The NIC getters
// (+0x961030 IP, +0x961090 gateway, +0x9610f0 DNS) refuse when the object's ready flags
// (+0x69/+0x6c/+0x6a) are still 0, always true on the fake cabinet card, so IP_ADDRESS sticks
// at +8=11. The fake NIC is answered instead (wl_netenv_fake's address, 192.168.1.11/24 when not
// linked, gw/DNS 192.168.1.1).

static void id8_nic_addrs(unsigned out[6], int which)
{
    unsigned ip = 0;
    if (!wl_netenv_fake_ip(&ip))
        ip = htonl(0xC0A8010B);
    unsigned mask = htonl(0xFFFFFF00);
    unsigned net = htonl(0xC0A80100);
    unsigned bcast = htonl(0xC0A801FF);
    unsigned gw = htonl(0xC0A80101);
    // IP getter: dword1=mask, dword2=ip for IP_ADDRESS's (mask & ip == keychip network).
    // Gateway getter: same shape with gateway/DNS in the first slots.
    if (which == 0)
    {
        out[0] = ip;
        out[1] = mask;
        out[2] = ip;
        out[3] = bcast;
        out[4] = gw;
        out[5] = net;
    }
    else
    {
        out[0] = gw;
        out[1] = mask;
        out[2] = gw;
        out[3] = ip;
        out[4] = gw;
        out[5] = net;
    }
}

typedef int(__stdcall *Id8NicGet)(unsigned *out);
static Id8NicGet oId8NicGetIp, oId8NicGetGw, oId8NicGetDns;
static int __stdcall id8_nic_get_ip(unsigned *out)
{
    if (!out)
        return (int)0xfffffffe;
    id8_nic_addrs(out, 0);
    return 0;
}
static int __stdcall id8_nic_get_gw(unsigned *out)
{
    if (!out)
        return (int)0xfffffffe;
    id8_nic_addrs(out, 1);
    return 0;
}
static int __stdcall id8_nic_get_dns(unsigned *out)
{
    if (!out)
        return (int)0xfffffffe;
    // +0x9610f0 writes ip @0 and a short @4; keep both gateway DNS.
    out[0] = htonl(0xC0A80101);
    ((unsigned short *)out)[2] = 53;
    return 0;
}

// alpbExGetOfflineCauseErrorNo (+0x9d40e0): after Auth Server IP is skipped, a later
// connect(0.0.0.0:0) leaves TIMEOUT 8103 here and the auth tick copies it to +0x61784: grey
// ALL.Net icon despite AUTH_OK. Once PowerOn has finished (phase 15), no offline cause is reported.
typedef int(__cdecl *Id8OfflineCause)(void);
static Id8OfflineCause oId8OfflineCause;
static int __cdecl id8_offline_cause(void)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    // Initial D 6: no auth state of the same shape to look at; its auth runs before any report
    if (!A->authRoot)
        return 0;
    int *auth = *(int **)(exe + A->authRoot);
    if (auth && !IsBadReadPtr(auth, 4) && auth[0] == 15)
        return 0;
    return oId8OfflineCause ? oId8OfflineCause() : 0;
}

static void id8_seed_userdb_ready_flags(unsigned char *exe);

// alpbExSetHostIpAddress (+0x9d3d90): DNS_WAN normally fills Auth Server IP (d3a74) from the
// resolved host-table slot. Without that, WaitStartRequest prints "Auth Server IP is not
// specified" and billing :8443 never runs: UserDB ready flags stay down and InitNetConfig
// never queues STORE_DB 0x20. Structure is {tag=0, ipv4 network-order} (see VA 0xd51680).
typedef int(__cdecl *Id8AlpbSetHostIp)(int type, void *value);
static void id8_set_auth_server_ip(unsigned char *exe)
{
    static volatile LONG once; // set with an address only: the server's name may be found later
    if (once)
        return;
    unsigned long ip = wl_allnet_artemis_ip();
    if (!ip || InterlockedCompareExchange(&once, 1, 0) != 0)
        return;
    Id8AlpbSetHostIp set = (Id8AlpbSetHostIp)(exe + A->setHostIp);
    struct
    {
        int tag;
        unsigned long ip;
    } v = {0, ip};
    int r0 = set(0, &v);
    int r1 = set(1, &v);
    const unsigned char *b = (const unsigned char *)&ip;
    wl_log("%s: alpbExSetHostIpAddress Auth=%u.%u.%u.%u -> %d/%d", A->tag, b[0], b[1], b[2], b[3], r0, r1);
}

typedef int(__cdecl *Id8AuthDispatch)(void *root);
static Id8AuthDispatch oId8AuthDispatch;
static int __cdecl id8_auth_dispatch(void *root)
{
    // DNS_LAN to DNS_WAN (6 to 9) need a real DNS, which the fake gateway has not: they are skipped,
    // straight to AUTH_INIT (10). No name is needed: allnet.cpp maps naominet to 192.0.2.1 and
    // proxies :80 to ArcServer.
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    int *auth = *(int **)(exe + A->authRoot);
    if (auth && !IsBadWritePtr(auth, 16))
    {
        int phase = auth[0];
        // AUTH_INIT itself must run: it builds the HTTP client at 0x1c0c268, which AUTH's PowerOn
        // uses. +0x34 cleared, else AUTH_INIT's "already done" path jumps straight to FATAL 0x320.
        // What DNS_WAN would have done is done here: Artemis published as Auth Server IP, so
        // billing can dial :8443.
        if (phase >= 6 && phase <= 9)
        {
            // Config (alw): DNS_LAN would set line-type +0x661 and router IPs at +4/+0x224/+0x444
            // as host-order integers (AUTH_INIT's 0xd5a450 checks them with htonl, not inet_addr).
            int *cfg = *(int **)(exe + A->cfgRoot);
            unsigned gwHost = 0xC0A80101; // 192.168.1.1 host order
            if (cfg && !IsBadWritePtr(cfg, 0x670))
            {
                unsigned char *c = (unsigned char *)cfg;
                if (!(c[0x661] & 0x0b))
                    c[0x661] = 0x01;
                if (!cfg[1])
                    cfg[1] = (int)gwHost;
                if (!cfg[0x224 / 4])
                    cfg[0x224 / 4] = (int)gwHost;
                if (!cfg[0x444 / 4])
                    cfg[0x444 / 4] = (int)gwHost;
                wl_log("initiald8: cfg IPs host-order +4=0x%x +224=0x%x +444=0x%x +661=0x%x", cfg[1], cfg[0x224 / 4],
                       cfg[0x444 / 4], c[0x661]);
            }
            id8_set_auth_server_ip(exe);
            if (auth[0xdcc / 4] < 0 || auth[0xdcc / 4] > 99)
                auth[0xdcc / 4] = 30;
            wl_log("initiald8: ALL.Net DNS phases %d -> AUTH_INIT (Auth IP seeded, +0x34=%d)", phase, auth[0x34 / 4]);
            auth[0x34 / 4] = 0;
            auth[0] = 10;
            auth[2] = 0;
        }
        else if (phase > 9)
            id8_set_auth_server_ip(exe); // not known yet when the phases were skipped
        // AUTH_OK: drop sticky 8103 TIMEOUT from the empty Auth Server connect.
        if (phase == 15 && !IsBadWritePtr(auth, 0x61788))
        {
            if (auth[0x61780 / 4] || auth[0x61784 / 4])
            {
                static volatile LONG cleared;
                if (InterlockedCompareExchange(&cleared, 1, 0) == 0)
                    wl_log("initiald8: AUTH_OK clear auth error +61780=%d +61784=%d", auth[0x61780 / 4],
                           auth[0x61784 / 4]);
                auth[0x61780 / 4] = 0;
                auth[0x61784 / 4] = 0;
            }
            // Seed UserDB ready flags once AUTH is up (object exists by then).
            static volatile LONG seeded;
            if (InterlockedCompareExchange(&seeded, 1, 0) == 0)
            {
                id8_seed_userdb_ready_flags(exe);
                wl_log("initiald8: UserDB ready flags seeded at AUTH_OK flags=%p",
                       *(void **)(exe + A->flags));
            }
            else
                id8_seed_userdb_ready_flags(exe);
            // Foreground status (0xDECCC0) reads the dword at the accounting object +8
            // (image +0x172E2B0). Zero takes the offline branch and logs
            // AR_WAIT_OFFLINE. A finished ReportingAccount does not advance it.
            // One accepted report is enough: the value is compared unsigned with the
            // 16-bit gate at +0x5CC, and any positive count leaves that branch.
            int *reports = (int *)(exe + A->reports);
            if (!IsBadWritePtr(reports, 4) && *reports <= 0)
            {
                unsigned short gate = *(unsigned short *)(exe + A->gate);
                *reports = 1;
                static volatile LONG noted;
                if (InterlockedCompareExchange(&noted, 1, 0) == 0)
                    wl_log("initiald8: accounting report count was 0 (gate=%u), counted this report", gate);
            }
        }
    }
    return oId8AuthDispatch(root);
}

typedef int(__cdecl *Id8AuthClientInit)(void *work, void *param);
static Id8AuthClientInit oId8AuthClientInit;
static int __cdecl id8_auth_client_init(void *work, void *param)
{
    int *p = (int *)param;
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    // TITLE_HOST (host order) so PowerOn goes to Artemis (TITLE_PORT via allnet), not the
    // fake shop gateway.
    unsigned long titleNet = wl_allnet_artemis_ip();
    unsigned long titleHost = titleNet ? ntohl(titleNet) : 0;
    if (p && !IsBadWritePtr(p, 0x44) && titleHost)
    {
        p[4] = (int)titleHost; // +0x10
        p[8] = (int)titleHost; // +0x20
    }
    if (p && !IsBadReadPtr(p, 0x44))
        wl_log("initiald8: auth client '%s'/'%s'/'%s' ip10=0x%x ip20=0x%x +c=%d +40=%d",
               p[0] && !IsBadStringPtrA((char *)p[0], 16) ? (char *)p[0] : "?",
               p[1] && !IsBadStringPtrA((char *)p[1], 16) ? (char *)p[1] : "?",
               p[2] && !IsBadStringPtrA((char *)p[2], 16) ? (char *)p[2] : "?", p[4], p[8], p[3], p[0x40 / 4]);
    int r = oId8AuthClientInit(work, param);
    wl_log("initiald8: auth client init -> %d (0x1c0c268=%p)", r, (void *)*(unsigned *)(exe + A->http));
    return r;
}

static void id8_seed_userdb_ready_flags(unsigned char *exe)
{
    unsigned char *flags = *(unsigned char **)(exe + A->flags);
    if (!flags || IsBadWritePtr(flags, 0x20) || !wl_allnet_artemis_ip())
        return;
    // The server's STORE_DB 0x11/0x13 answers do not carry the 0x1000000N shop messages that set
    // these. +4 is left clear; +5 is "busy" and must be 0 for 0x7a9690.
    flags[5] = 0;
    flags[8] = 1;
    flags[9] = 1;
    flags[0xb] = 1;
    flags[0xc] = 1;
    flags[0xd] = 1;
    flags[0xe] = 1;
    if (A->ready2)
        flags[A->ready2] = 1;
    flags[A->ready] = 1;
    unsigned char *cd8 = *(unsigned char **)(exe + A->cd8);
    if (cd8 && !IsBadWritePtr(cd8, 8))
        cd8[7] = 1;
}

// UserDB queue gate (VA 0x69ad70, RVA 0x29ad70): InitNetConfig only sends STORE_DB 0x20 when
// these ready flags on the object at RVA 0xfa8ce8 are set. Logged: they tell which of the server's
// answers is missing.
typedef unsigned char(__fastcall *Id8UserDbQueue)(void *self, void *edx, void *req);
static Id8UserDbQueue oId8UserDbQueue;
static unsigned char __fastcall id8_userdb_queue(void *self, void *edx, void *req)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    id8_seed_userdb_ready_flags(exe);
    unsigned char *flags = *(unsigned char **)(exe + A->flags);
    unsigned char r = oId8UserDbQueue(self, edx, req);
    static volatile LONG n;
    LONG i = InterlockedIncrement(&n);
    if (i <= 12)
    {
        if (flags && !IsBadReadPtr(flags, 0x20))
        {
            unsigned char *cd8 = *(unsigned char **)(exe + A->cd8);
            wl_log("initiald8: UserDB queue %s +4=%u +5=%u +8=%u +9=%u +b=%u +c=%u +d=%u +e=%u +10=%u +15=%u "
                   "cd8+7=%u",
                   r ? "OK" : "NG", flags[4], flags[5], flags[8], flags[9], flags[0xb], flags[0xc], flags[0xd],
                   flags[0xe], flags[0x10], flags[A->ready], cd8 && !IsBadReadPtr(cd8, 8) ? cd8[7] : 0xff);
        }
        else
            wl_log("initiald8: UserDB queue %s (flags=%p)", r ? "OK" : "NG", flags);
    }
    return r;
}

// Queue wrapper (VA 0x69afb0): used by some UserDB jobs; InitNetConfig uses manager vtable+0x50 instead.
typedef unsigned char(__fastcall *Id8UserDbWrap)(void *self, void *edx, void *req);
static Id8UserDbWrap oId8UserDbWrap;
static unsigned char __fastcall id8_userdb_wrap(void *self, void *edx, void *req)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    id8_seed_userdb_ready_flags(exe);
    unsigned char r = oId8UserDbWrap(self, edx, req);
    static volatile LONG n;
    LONG i = InterlockedIncrement(&n);
    if (i <= 16 && req && !IsBadReadPtr(req, 0x20))
    {
        unsigned *u = (unsigned *)req;
        wl_log("initiald8: UserDB wrap %s req+4=0x%x +8=0x%x +10=0x%x +14=0x%x", r ? "OK" : "NG", u[1], u[2],
               u[4], u[5]);
    }
    return r;
}

// InitNetConfig (VA 0x8f9960 / RVA 0x4f9960): seed flags before submit, log manager vtable+0x50.
typedef void(__fastcall *Id8InitNetConfig)(void *self, void *edx);
static Id8InitNetConfig oId8InitNetConfig;
static void __fastcall id8_init_netconfig(void *self, void *edx)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    id8_seed_userdb_ready_flags(exe);
    unsigned *s = (unsigned *)self;
    unsigned st0 = 0, f14_0 = 0;
    if (s && !IsBadReadPtr(s, 0x90))
    {
        st0 = s[0x4c / 4];
        f14_0 = s[0x5c / 4];
    }
    void *mgr = A->mgr ? *(void **)(exe + A->mgr) : NULL; // VA 0x13a730c, RVA 0xfa730c
    void *fn = NULL;
    if (mgr && !IsBadReadPtr(mgr, 4))
    {
        void **vt = *(void ***)mgr;
        if (vt && !IsBadReadPtr(vt, 0x54))
            fn = vt[0x50 / 4];
    }
    static volatile LONG n;
    LONG i = InterlockedIncrement(&n);
    if (i <= 8)
        wl_log("initiald8: InitNetConfig #%d before st=0x%x +14=0x%x mgr=%p vt50=%p", (int)i, st0, f14_0, mgr, fn);
    oId8InitNetConfig(self, edx);
    if (i <= 8 && s && !IsBadReadPtr(s, 0x90))
        wl_log("initiald8: InitNetConfig #%d after  st=0x%x +14=0x%x mode=%u retry=%u", (int)i, s[0x4c / 4],
               s[0x5c / 4], s[8 / 4], s[0x8c / 4]);
}

static void id8_auth_infra_hook(void)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    unsigned char *ip = exe + A->nicIp, *gw = exe + A->nicGw, *dns = exe + A->nicDns;
    if (ip[0] == 0xA1)
        wl_hook_code(ip, (void *)id8_nic_get_ip, (void **)&oId8NicGetIp, "Initial D 8's ALL.Net NIC IP getter (+0x961030)");
    if (gw[0] == 0xA1)
        wl_hook_code(gw, (void *)id8_nic_get_gw, (void **)&oId8NicGetGw, "Initial D 8's ALL.Net NIC gateway getter (+0x961090)");
    if (dns[0] == 0xA1)
        wl_hook_code(dns, (void *)id8_nic_get_dns, (void **)&oId8NicGetDns, "Initial D 8's ALL.Net NIC DNS getter (+0x9610f0)");
    unsigned char *d = exe + A->authDispatch;
    if (d[0] == 0x53 && d[1] == 0x8B && d[2] == 0x5C)
        wl_hook_code(d, (void *)id8_auth_dispatch, (void **)&oId8AuthDispatch, "Initial D 8's ALL.Net auth dispatcher (+0x956660)");
    unsigned char *ci = exe + A->authClient;
    if (ci[0] == 0x53 && ci[1] == 0x55)
        wl_hook_code(ci, (void *)id8_auth_client_init, (void **)&oId8AuthClientInit,
                     "Initial D 8's ALL.Net auth HTTP client init (+0x95a450)");
    unsigned char *off = exe + A->offlineCause;
    if (off[0] == 0x56)
        wl_hook_code(off, (void *)id8_offline_cause, (void **)&oId8OfflineCause,
                     "Initial D 8 alpb offline cause (+0x9d40e0)");
    unsigned char *q = exe + A->udbQueue;
    if (q[0] == 0x53 && q[1] == 0x8B)
        wl_hook_code(q, (void *)id8_userdb_queue, (void **)&oId8UserDbQueue, "Initial D 8 UserDB queue (RVA +0x29ad70)");
    unsigned char *w = exe + A->udbWrap;
    if (w[0] == 0x56 && w[1] == 0x8B)
        wl_hook_code(w, (void *)id8_userdb_wrap, (void **)&oId8UserDbWrap, "Initial D 8 UserDB wrap (RVA +0x29afb0)");
    unsigned char *nc = exe + A->initNetConfig;
    if (A->initNetConfig && nc[0] == 0x53 && nc[1] == 0x56)
        wl_hook_code(nc, (void *)id8_init_netconfig, (void **)&oId8InitNetConfig,
                     "Initial D 8 InitNetConfig (RVA +0x4f9960)");
}

// ------------------------------------------------------------------------------
// Initial D 8's text boxes (+0x6ccc0: mode, destination, source, size) take their UTF-8 text from
// the screen's layout; its converter to UTF-16 (+0x98aab0) stops at a byte it cannot read without
// writing the end. The wheel calibration's (ADVcali010_n_D7) ends on such a byte, a character cut,
// in a box that new leaves uncleared: the text then runs on into whatever memory follows, and
// characters the fonts lack (a glyph never made) crash the game at +0x7096ce, one start in two.
// The box cleared first, its text ends where the converter stops.
// ------------------------------------------------------------------------------

// Card stocker cleaning during InitCard: it waits for a card stocker that is not there, forever
// unless ViewChange (JVS bit 9 / KEY_V) cancels it. The button is pulsed here, so that a player
// without one is not stuck.
static volatile LONG g_id8CleaningCancel;

static DWORD WINAPI id8_cleaning_cancel_thread(LPVOID)
{
    wl_log("initiald8: auto-cancel card stocker cleaning (ViewChange / V)");
    DWORD end = GetTickCount() + 120000;
    while (InterlockedCompareExchange(&g_id8CleaningCancel, 1, 1) == 1 && GetTickCount() < end)
    {
        WlInput *v = &g_id6Inputs[ID6_VIEW];
        wl_input_hold(v, v->rawHigh);
        Sleep(100);
        wl_input_release(v);
        Sleep(500);
    }
    wl_input_release(&g_id6Inputs[ID6_VIEW]);
    return 0;
}

// The game's emptied printf (Initial D 8 exe+0x7850) and its network library's log copied to the log;
// a sequence's start also drives the cleaning screen's cancel (InitCard)
static void __cdecl id8_printf(const char *format, ...)
{
    // alib's levels, which the game sets once its libraries start: kept at its level 3 (the
    // accounting report's steps)
    if (A == &g_id8Addrs)
    {
        unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
        if (*(int *)(exe + 0xf97c6c) < 9)
            *(int *)(exe + 0xf97c6c) = 9;
        *(int *)(exe + 0x1728c68) = 3;
    }
    if (!format || IsBadReadPtr(format, 1))
        return;
    char text[600];
    va_list args;
    va_start(args, format);
    _vsnprintf_s(text, sizeof text, _TRUNCATE, format, args);
    va_end(args);
    size_t n = strlen(text);
    while (n && (text[n - 1] == '\n' || text[n - 1] == '\r'))
        text[--n] = 0;
    wl_log("%s: %s [%p]", A->tag, text, _ReturnAddress());

    if (strstr(text, "OFFLINE") || strstr(text, "AR Wait"))
    {
        unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
        unsigned char *flags = *(unsigned char **)(exe + A->flags);
        unsigned char *cd8 = *(unsigned char **)(exe + A->cd8);
        int reports = 0;
        if (!IsBadReadPtr(exe + A->reports, 4))
            reports = *(int *)(exe + A->reports);
        if (flags && !IsBadReadPtr(flags, 0x16))
            wl_log("initiald8: shop flags at '%s' reports=%d +4=%u +5=%u +8=%u +9=%u +b=%u +c=%u +10=%u +15=%u cd8+7=%u",
                   text, reports, flags[4], flags[5], flags[8], flags[9], flags[0xb], flags[0xc], flags[0x10], flags[A->ready],
                   cd8 && !IsBadReadPtr(cd8, 8) ? cd8[7] : 0xff);
    }
    if (strstr(text, "Sequence Created: InitCard"))
    {
        if (InterlockedCompareExchange(&g_id8CleaningCancel, 1, 0) == 0)
            CloseHandle(CreateThread(NULL, 0, id8_cleaning_cancel_thread, NULL, 0, NULL));
    }
    else if (strstr(text, "Sequence Created: InitNetwork"))
        InterlockedExchange(&g_id8CleaningCancel, 0);
}

// alib (ALPB, the billing and accounting report) logs at its level 3 and below
static void __cdecl id8_alib_log(int level, const char *file, int line, const char *function, const char *format, ...)
{
    char text[512];
    va_list args;
    va_start(args, format);
    _vsnprintf(text, sizeof text - 1, format, args);
    va_end(args);
    text[sizeof text - 1] = 0;
    size_t n = strlen(text);
    while (n && (text[n - 1] == '\n' || text[n - 1] == '\r'))
        text[--n] = 0;
    wl_log("alib %d: %s: %s", level, function && !IsBadStringPtrA(function, 128) ? function : "?", text);
    (void)file;
    (void)line;
}

static void id8_trace(void)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    void *unused = NULL;
    if (A == &g_id8Addrs)
    {
        if (*(int *)(exe + 0x1728c68) < 3)
            *(int *)(exe + 0x1728c68) = 3;
        wl_hook_code(exe + 0x9d5790, (void *)id8_alib_log, &unused, "alib's log (+0x9d5790)");
    }
    if (A == &g_id6Addrs)
    {
        wl_hook_code(exe + 0x8304d0, (void *)id8_alib_log, &unused, "alib's log (Initial D 6, +0x8304d0)");
        *(int *)(exe + 0x13e54e0) = 3;
    }
    unsigned char *at = exe + A->printfAt;
    static const unsigned char was[5] = {0xC3, 0xCC, 0xCC, 0xCC, 0xCC};
    unsigned char jmp[5] = {0xE9};
    LONG rel = (LONG)((unsigned char *)id8_printf - (at + 5));
    memcpy(jmp + 1, &rel, 4);
    wl_patch_code(at, was, jmp, 5, "the game's emptied printf to the log");
    unsigned char *net = exe + A->netLog;
    if (net[0] == 0x8B && net[1] == 0x0D)
        wl_hook_code(net, (void *)id8_printf, &unused, "the network library's log");
}

typedef void(__cdecl *SetText)(int mode, wchar_t *dst, const char *src, int size);
static SetText oid8_set_text;

static void __cdecl id8_set_text(int mode, wchar_t *dst, const char *src, int size)
{
    if (dst && size > 0)
        memset(dst, 0, (size_t)size);
    oid8_set_text(mode, dst, src, size);
}

static void id8_text_ended(void)
{
    unsigned char *base = (unsigned char *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    unsigned char *end = base + nt->OptionalHeader.SizeOfImage;
    // mov ebx, [esp+40h] (the source); its strlen; mov ecx, [esp+38h] (the mode); sub eax, edx; sub ecx, 0
    static const unsigned char body[] = {0x8B, 0x5C, 0x24, 0x40, 0x8B, 0xC3, 0x8D, 0x50, 0x01, 0x90, 0x8A, 0x08, 0x40,
                                         0x84, 0xC9, 0x75, 0xF9, 0x8B, 0x4C, 0x24, 0x38, 0x2B, 0xC2, 0x83, 0xE9, 0x00};
    unsigned char *at = image_find(base, end, body, sizeof body);
    unsigned char *fn = at ? at - 0x26 : NULL; // push -1; push <handler>
    if (!fn || fn[0] != 0x6A || fn[1] != 0xFF || fn[2] != 0x68 ||
        !wl_hook_code(fn, (void *)id8_set_text, (void **)&oid8_set_text, "the text boxes cleared before their text"))
        wl_log("initiald8: the text boxes' setter not found: the wheel calibration may crash the game");
}

// Initial D 8's text drawing (+0x709460, a text object, its string at +0) looks each character up in
// its fonts (+0x738830) and reads the glyph with no check: a character no font has crashes the game
// (read 00000034 at +0x7096CE), as on the Story result's car panel (RSLmain020 scene 5). The
// missing character is skipped (the loop's next step, +0x70995E) and the text logged.
#ifndef _WIN64
static DWORD g_id8GlyphNext;
static void __cdecl id8_glyph_missing(unsigned char *frame)
{
    static int logged;
    if (logged++ >= 8)
        return;
    const char *text = *(const char **)(frame + 8);
    unsigned short code = *(unsigned short *)(frame - 0x86);
    char hex[200];
    int len = 0;
    for (int i = 0; text && !IsBadReadPtr(text + i, 1) && text[i] && i < 60; i++)
        len += snprintf(hex + len, sizeof hex - len, "%02x", (unsigned char)text[i]);
    hex[len] = 0;
    wl_log("initiald8: character 0x%04x in no font, skipped; the text: \"%.60s\" (%s)", code, text ? text : "?", hex);
}
static void __declspec(naked) id8_glyph_check(void)
{
    __asm {
        mov edx, dword ptr [ebp - 0x948]
        test edx, edx
        jnz found
        pushad
        push ebp
        call id8_glyph_missing
        add esp, 4
        popad
        add esp, 4
        jmp dword ptr [g_id8GlyphNext]
    found:
        ret
    }
}

static DWORD g_idGearOff, g_idTopOff; // the gearbox's gear and top gear
static void __cdecl id_manual_gear(unsigned char *box)
{
    static LONG logged; // the gear last said in the log, 0 once the lever is let go
    LONG want = g_idHGear;
    int *gear = (int *)(box + g_idGearOff), top = *(int *)(box + g_idTopOff);
    if (want <= 0 || top <= 0)
    {
        logged = 0;
        return;
    }
    if (want > top)
        want = top;
    if (*gear != want && want != logged)
        wl_log("%s: H shifter: gear %d engaged (the car was in %d, top %d)", g_game->name, (int)want, *gear, top);
    logged = want;
    *gear = want;
}
// Initial D 7 and 8: "push 0xf; call <the pad's bit n pressed this frame>" with the gearbox in edi,
// replaced by a call here and two nops
static DWORD g_idPadBit;
static void __declspec(naked) id_manual_gear_call(void)
{
    __asm {
        pushad
        push edi
        call id_manual_gear
        add esp, 4
        popad
        pop edx // back to the game after the two nops, which pops the argument pushed here
        push 0xf
        push edx
        jmp dword ptr [g_idPadBit]
    }
}
// Initial D 6: "mov ecx, [the pad]; xor edi, edi" with the gearbox in eax, replaced by a call here and
// three nops (the pad's bits read inline after)
static DWORD g_idPad;
static void __declspec(naked) id_manual_gear_inline(void)
{
    __asm {
        pushad
        push eax
        call id_manual_gear
        add esp, 4
        popad
        mov ecx, dword ptr [g_idPad]
        mov ecx, dword ptr [ecx]
        xor edi, edi
        ret
    }
}

static void id_manual_gear_hook(int id6, int id7)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    // Before the site: cmp byte ptr [gearbox+<auto>], 0; jne (the gearbox's MT test just before)
    unsigned char before[9] = {0x80, (unsigned char)(id6 ? 0xB8 : 0xBF), 0, 0, 0, 0, 0x00, 0x0F, 0x85};
    unsigned char expect[8], patch[8];
    DWORD autoOff, padFn = 0, len;
    unsigned char *at;
    if (id6)
    {
        at = exe + 0x16e91c, autoOff = 0x954, g_idGearOff = 0x97c, g_idTopOff = 0x980;
        g_idPad = (DWORD)(exe + 0xc6c5e8); // mov ecx, dword ptr [0x106c5e8]; xor edi, edi
        static const unsigned char mov[8] = {0x8B, 0x0D, 0, 0, 0, 0, 0x33, 0xFF};
        memcpy(expect, mov, 8);
        memcpy(expect + 2, &g_idPad, 4);
        len = 8;
    }
    else
    {
        if (id7)
            at = exe + 0x180a7b, autoOff = 0x97c, g_idGearOff = 0x9a4, g_idTopOff = 0x9a8, padFn = (DWORD)(exe + 0x9560);
        else
            at = exe + 0x6dbf60, autoOff = 0x9a4, g_idGearOff = 0x9e4, g_idTopOff = 0x9e8, padFn = (DWORD)(exe + 0xa790);
        expect[0] = 0x6A, expect[1] = 0x0F, expect[2] = 0xE8; // push 0xf; call
        DWORD rel = padFn - (DWORD)(at + 7);
        memcpy(expect + 3, &rel, 4);
        len = 7;
    }
    memcpy(before + 2, &autoOff, 4);
    if (IsBadReadPtr(at - 13, 21) || memcmp(at - 13, before, sizeof before) || memcmp(at, expect, len))
    {
        wl_log("%s: the manual gearbox not found: an H lever's gears stay pushes and pulls counted from 1st", g_game->name);
        return;
    }
    g_idPadBit = padFn;
    DWORD rel = (DWORD)(id6 ? id_manual_gear_inline : id_manual_gear_call) - (DWORD)(at + 5);
    patch[0] = 0xE8;
    memcpy(patch + 1, &rel, 4);
    memset(patch + 5, 0x90, 3);
    if (wl_patch_code(at, expect, patch, len, "an H lever's gear engaged by the manual gearbox itself"))
        InterlockedExchange(&g_idManualHook, 1);
}

// D coin charge in free play: the Factory menu (seqTerminalMenu, +0x5FFC6C) and the tuning screen
// (+0x43EA5F) drop their "D coin charge" when the credit object says free play (vtable +0x28 ->
// +0xA06600, the free play byte at +0xFD3782), as SEGA's own cabinets sold the coins for credits.
// In free play the charge screen takes no credit: the coins of the offer are given at once.
// Only with FREE_PLAY_DCOIN (off by default: the game as SEGA made it).
static void id8_dcoin_free_play(void)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    // test al, al; jnz (free play: the item off)
    static const unsigned char menu[] = {0x84, 0xC0, 0x75, 0x10}, tuning[] = {0x84, 0xC0, 0x75, 0x07};
    static const unsigned char menuFix[] = {0x84, 0xC0, 0x90, 0x90};
    static const unsigned char tuningFix[] = {0x84, 0xC0, 0x90, 0x90};
    if (!memcmp(exe + 0x5ffc84, menu, sizeof menu))
        wl_patch_code(exe + 0x5ffc84, menu, menuFix, sizeof menu, "the Factory's D coin charge kept in free play");
    else
        wl_log("initiald8: the Factory's free play check not found: no D coin charge in free play");
    if (!memcmp(exe + 0x43ea79, tuning, sizeof tuning))
        wl_patch_code(exe + 0x43ea79, tuning, tuningFix, sizeof tuning, "the tuning's D coin charge kept in free play");
    else
        wl_log("initiald8: the tuning's free play check not found: no D coin charge there in free play");
    // The stamp card (seqPlayStamp, +0x890000, its D coin at 10 stamps) and the stamps' count at the
    // start of a play (+0x86D250) skip themselves in free play too: test al, al; jnz near
    static const unsigned char stamp[] = {0x84, 0xC0, 0x0F, 0x85, 0xE8, 0x00, 0x00, 0x00};
    static const unsigned char count[] = {0x84, 0xC0, 0x0F, 0x85, 0xA3, 0x00, 0x00, 0x00};
    static const unsigned char stampFix[] = {0x84, 0xC0, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
    if (!memcmp(exe + 0x490081, stamp, sizeof stamp))
        wl_patch_code(exe + 0x490081, stamp, stampFix, sizeof stamp, "the stamp card kept in free play");
    else
        wl_log("initiald8: the stamp card's free play check not found: no stamps in free play");
    if (!memcmp(exe + 0x46d2c5, count, sizeof count))
        wl_patch_code(exe + 0x46d2c5, count, stampFix, sizeof count, "the stamps' count kept in free play");
    else
        wl_log("initiald8: the stamps' count free play check not found");
}

static void id8_glyph_guard(void)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    static const unsigned char expect[] = {0x8B, 0x95, 0xB8, 0xF6, 0xFF, 0xFF, 0x83, 0x7A, 0x34, 0x00};
    unsigned char *at = exe + 0x7096c8;
    if (memcmp(at, expect, sizeof expect))
    {
        wl_log("initiald8: the text drawing's glyph read not found: a character in no font crashes the game");
        return;
    }
    g_id8GlyphNext = (DWORD)(exe + 0x70995e);
    unsigned char call[6] = {0xE8, 0, 0, 0, 0, 0x90};
    DWORD rel = (DWORD)id8_glyph_check - (DWORD)(at + 5);
    memcpy(call + 1, &rel, 4);
    wl_patch_code(at, expect, call, sizeof call, "a character in no font skipped instead of crashing");
}

#endif

// The close time (test menu CLOSE SETTING, kept at [settings]+0x36): its countdown (Initial D 8
// +0x6075F0, 7 +0x570760, 6 +0x53BDE0, found by its first instructions) gives the minutes left, 0
// when closed, 0x1F when off or more than 30 minutes away. Set, the game refuses cards and continues
// before it ("ただいまの時間はカードを使ったプレイや、コンティニューができません") and then reboots itself.
// Always "off": a home cabinet does not close.
static void id_no_close_time(void)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(exe + ((IMAGE_DOS_HEADER *)exe)->e_lfanew);
    unsigned char *end = exe + nt->OptionalHeader.SizeOfImage - 16;
    // push ecx; push esi; mov esi, [settings]; add esi, 36h; push edi; movzx edi, byte [esi]; test edi, edi; jnz
    for (unsigned char *p = exe + 0x1000; p < end; p++)
        if (p[0] == 0x51 && p[1] == 0x56 && p[2] == 0x8B && p[3] == 0x35 && p[8] == 0x83 && p[9] == 0xC6 && p[10] == 0x36 &&
            p[11] == 0x57 && p[12] == 0x0F && p[13] == 0xB6 && p[14] == 0x3E && p[15] == 0x85)
        {
            unsigned char was[6], off[6] = {0xB8, 0x1F, 0x00, 0x00, 0x00, 0xC3}; // mov eax, 1Fh; ret
            memcpy(was, p, sizeof was);
            wl_patch_code(p, was, off, sizeof off, "the close time (card refusal, daily reboot) off");
            return;
        }
    wl_log("%s: the close time's countdown not found: the game may still close and reboot", A->tag);
}

#ifndef _WIN64
// The wheel's start sequence (Initial D 8 +0x37CB50, 7 +0x336F80, 6 +0x3188B0) leaves a real motor the
// time to move; the emulated board needs none. Faster only with WHEEL_FAST_START: the emulated
// board's output may drive a real motor, and a real board ([Emulation] EMULATE_DRIVEBOARD = false) has one
#define ID_WHEEL_START_SPEED 8
typedef char(__fastcall *IdWheelStart)(void *self, void *edx, int elapsed);
static IdWheelStart oIdWheelStart;
static char __fastcall id_wheel_start(void *self, void *edx, int elapsed)
{
    static int speed; // the settings are read once the game runs
    if (!speed)
    {
        int fast = wl_game_option_bool("WHEEL_FAST_START"), emulated = wl_settings_get_bool("Emulation", "EMULATE_DRIVEBOARD", 1);
        speed = fast && emulated ? ID_WHEEL_START_SPEED : 1;
        wl_log("%s: the servoboard's start timetable %s", A->tag,
               speed > 1 ? "shortened (WHEEL_FAST_START)"
                         : (fast ? "kept: a real board (EMULATE_DRIVEBOARD false)" : "kept (WHEEL_FAST_START false)"));
    }
    return oIdWheelStart(self, edx, elapsed > 0 ? elapsed * speed : elapsed);
}

// Initial D 6, 7 and 8 wait at their start for things a PC does not have:
// - a whole country's cabinets calling ALL.Net at the same time: the first accounting report is put off by
//   0 to 60 s, by the keychip's serial (Initial D 8 +0x9517A3);
// - a cabinet's screen changing its mode, 3 s each time (+0x7475F5): in windowed mode it does not change;
// - the wheel's motor, above.
static void id_fast_start(void)
{
    unsigned char *exe = (unsigned char *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(exe + ((IMAGE_DOS_HEADER *)exe)->e_lfanew);
    unsigned char *end = exe + nt->OptionalHeader.SizeOfImage;
    // imul edx, edx, 4000; pop edi; pop esi; pop ebp; xor ecx, esp; mov [ebx], edx
    static const unsigned char delay[] = {0x69, 0xD2, 0xA0, 0x0F, 0x00, 0x00, 0x5F, 0x5E, 0x5D, 0x33, 0xCC, 0x89, 0x13};
    static const unsigned char noDelay[] = {0x33, 0xD2, 0x90, 0x90, 0x90, 0x90}; // xor edx, edx
    unsigned char *at = image_find(exe, end, delay, sizeof delay);
    if (!at || !wl_patch_code(at, delay, noDelay, sizeof noDelay, "ALL.Net's first accounting report without its 0-60 s delay"))
        wl_log("%s: the accounting report's delay not found: the network check may wait up to 60 s", A->tag);
    // or eax, 40h; mov ecx, [ebp-0DCh]; mov [ecx], eax; push 3000; call [Sleep]
    static const unsigned char sleep[] = {0x83, 0xC8, 0x40, 0x8B, 0x8D, 0x24, 0xFF, 0xFF, 0xFF, 0x89, 0x01, 0x68, 0xB8, 0x0B, 0x00, 0x00, 0xFF, 0x15};
    static const unsigned char push3000[] = {0x68, 0xB8, 0x0B, 0x00, 0x00}, push0[] = {0x68, 0x00, 0x00, 0x00, 0x00};
    at = image_find(exe, end, sleep, sizeof sleep);
    // Out of windowed mode the screen does change its mode
    if (g_wl.windowed &&
        (!at || !wl_patch_code(at + 11, push3000, push0, sizeof push0, "the 3 s wait after a display mode change (windowed mode)")))
        wl_log("%s: the display mode change's 3 s wait not found", A->tag);
    // push esi; mov esi, ecx; mov eax, [esi+0Ch]; add eax, -4; push edi; cmp eax, 12h; ja; mov edi, [esp+0Ch]; jmp [table]
    static const unsigned char wheel[] = {0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x0C, 0x83, 0xC0, 0xFC, 0x57, 0x83,
                                          0xF8, 0x12, 0x77, 0x28, 0x8B, 0x7C, 0x24, 0x0C, 0xFF, 0x24, 0x85};
    at = image_find(exe, end, wheel, sizeof wheel);
    if (!at || !wl_hook_code(at, (void *)id_wheel_start, (void **)&oIdWheelStart, "the servoboard's start timetable (WHEEL_FAST_START)"))
        wl_log("%s: the servoboard's start timetable not found: kept", A->tag);
}
#endif

#define COUNT(a) (int)(sizeof a / sizeof a[0])

// Sonic & Sega All-Stars Racing's link between cabinets (link.h, [Game.ssasr] LINK): UDP only, its
// sync on 47616 and 47872 broadcast to 192.168.88.255, its match presence to 255.255.255.255:48879.
// It gives itself 192.168.88.<CABINET ID> (its test menu's, in the SRAM), not the platform's
// address: those addresses are LINK's PCs (wl_link_virtual_net). Its own address is made once
// (+0x16e48: the CABINET ID, [settings + 0x10], shifted into 192.168.88.<id>): made there from the
// link's number instead, so that cloned cabinets (one SRAM, one CABINET ID) and LINK = AUTO's
// numbers work without setting the test menu

static void ssr_settings(void)
{
    if (!wl_link_settings(GetModuleHandleW(NULL)))
        return;
    wl_link_virtual_net("192.168.88");
    // mov ecx, [eax+10h]; shl ecx, 18h; or ecx, 58A8C0h -> mov ecx, 192.168.88.<k>; 7 nops
    static const unsigned char was[12] = {0x8B, 0x48, 0x10, 0xC1, 0xE1, 0x18, 0x81, 0xC9, 0xC0, 0xA8, 0x58, 0x00};
    unsigned char now[12] = {0xB9, 0xC0, 0xA8, 0x58, (unsigned char)wl_link_cabinet(), 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
    char what[96];
    snprintf(what, sizeof what, "its own address 192.168.88.%d (the link's number, not the test menu's CABINET ID)", wl_link_cabinet());
    if (!wl_patch_code((void *)0x416E48, was, now, sizeof now, what))
        wl_log("game: Sonic linked, cabinet %d: unexpected code at +0x16e48, its test menu's CABINET ID must be %d", wl_link_cabinet(),
               wl_link_cabinet());
}

// Sega Racing Classic's link (link.h, [Game.src] LINK), 4 cabinets, UDP only: its node k (MAIN 0,
// the SUBs their CAR NUMBER less one, the menu showing 2 to 4) is 192.168.75.(1 + k); the SUBs send
// to MAIN's UDP 26666, MAIN answers
// with the nodes' addresses, then each sends its frames to every node's UDP 26665. Those addresses
// are LINK's PCs (wl_link_virtual_net); the address it asks the platform for is 192.168.75.<its
// place in LINK>. Its GAME ASSIGNMENTS are taken from the link (src_link_assignments); with another
// build, its test menu must agree: START UP MODE MAIN on LINK's PC 1, TOTAL NODES LINK's count; SUB
// on PC k, CAR NUMBER k (as its menu shows it)

// Its amLib's own messages (amSramInit, amEepromInit, amBackupInit: why its test menu's settings
// are not kept), printed only at its modules' debug levels (0 in its build): made 1, its
// printing (+0x27c2e0: function, line, format, ...) logged
static void __cdecl src_amlib_print(const char *function, int line, const char *format, ...)
{
    static volatile LONG logged;
    static char last[256];
    if (!format || logged > 300)
        return;
    char text[256];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    size_t n = strlen(text);
    while (n && (text[n - 1] == '\n' || text[n - 1] == '\r'))
        text[--n] = 0;
    if (!strcmp(text, last))
        return;
    snprintf(last, sizeof last, "%s", text);
    InterlockedIncrement(&logged);
    wl_log("game: amLib %s (%d): %s", function ? function : "?", line, text);
}

static void src_amlib_messages(void)
{
    static const unsigned char printWas[8] = {0x8B, 0x4C, 0x24, 0x0C, 0x8B, 0x54, 0x24, 0x08};
    void *print = (void *)0x67C2E0, *unused = NULL;
    if (!src_known_build("its amLib's messages") || memcmp(print, printWas, sizeof printWas))
        return;
    wl_hook_code(print, (void *)src_amlib_print, &unused, "its amLib's messages (+0x27c2e0)");
    // Each of its modules' debug level (every use: "1 or more, print"): amDipsw, amEeprom, amSram,
    // amBackup, amPlatform (the backup's devices by the board), amOemstring and the others
    static const ULONG_PTR levels[] = {0x123F8C0, 0x123F8CC, 0x123F8D0, 0x123F8D4, 0x123F8D8, 0x123FCE8,
                                       0x1240208, 0x1243C18, 0x1244520, 0x1248538, 0x124C7CC};
    for (size_t i = 0; i < sizeof levels / sizeof levels[0]; i++)
        *(volatile int *)levels[i] = 1;
}

// Its pixel shader (rom/shader/m2.fxo, ps_2_0): the texture's red times 4 the column, the
// vertex's second texture coordinate the row of its colour RAM, a 64x1024 texture read without
// filtering: both fall on the edge of a texel or just past it, which a board other than ATI's
// rounds the other way (NVIDIA's: another row, the red specks on the road). Replaced by the same
// shader with the column and the row taken in the middle of their texel
static const DWORD g_srcPixelShader[] = {
    0xFFFF0200, 0x05000051, 0xA00F0001, 0x40800000, 0x3F000000, 0x3F800000, 0x00000000, 0x0200001F, 0x80000000, 0x900F0000, 0x0200001F,
    0x80000000, 0xB0030000, 0x0200001F, 0x80000000, 0xB0030001, 0x0200001F, 0x90000000, 0xA00F0800, 0x0200001F, 0x90000000, 0xA00F0801,
    0x03000042, 0x800F0000, 0xB0E40000, 0xA0E40800, 0x02000001, 0x80020001, 0xB0550001, 0x03000005, 0x80010001, 0x80000000, 0xA0000001,
    0x03000042, 0x800F0001, 0x80E40001, 0xA0E40801, 0x03000002, 0x80070000, 0x80E40000, 0x80E40000, 0x03000005, 0x80080002, 0x80FF0000,
    0x90FF0000, 0x04000004, 0x80070000, 0x80E40001, 0xA0550001, 0x80E40000, 0x0300000A, 0x80010001, 0x80000000, 0xA0AA0001, 0x0300000A,
    0x80020001, 0x80550000, 0xA0AA0001, 0x0300000A, 0x80040001, 0x80AA0000, 0xA0AA0001, 0x03000005, 0x80070002, 0x80E40001, 0x90E40000,
    0x04000058, 0x800F0000, 0xA1000000, 0x90E40000, 0x80E40002, 0x02000001, 0x800F0800, 0x80E40000, 0x0000FFFF,
};
static const char g_srcPixelShaderFixed[] = "ps_2_0\n"
                                            "def c1, 4, 0.5, 1, 0\n"
                                            "def c2, 64, 1024, 0.25, 0.5\n"
                                            "def c3, 0.015625, 0.0009765625, 0, 0\n"
                                            "dcl v0\n"
                                            "dcl t0.xy\n"
                                            "dcl t1.xy\n"
                                            "dcl_2d s0\n"
                                            "dcl_2d s1\n"
                                            "texld r0, t0, s0\n"
                                            "mul r1.x, r0.x, c1.x\n"
                                            "mov r1.y, t1.y\n"
                                            "mad r1.xy, r1, c2, c2.z\n" // the texel, a quarter past its edge
                                            "frc r3.xy, r1\n"
                                            "add r1.xy, r1, -r3\n"
                                            "add r1.xy, r1, c2.w\n" // its middle
                                            "mul r1.xy, r1, c3\n"
                                            "texld r1, r1, s1\n"
                                            "add r0.xyz, r0, r0\n"
                                            "mul r2.w, r0.w, v0.w\n"
                                            "mad r0.xyz, r1, c1.y, r0\n"
                                            "min r1.x, r0.x, c1.z\n"
                                            "min r1.y, r0.y, c1.z\n"
                                            "min r1.z, r0.z, c1.z\n"
                                            "mul r2.xyz, r1, v0\n"
                                            "cmp r0, -c0.x, v0, r2\n"
                                            "mov oC0, r0\n";

// Its link's start (+0x41ea00) reads its test menu's GAME ASSIGNMENTS through three calls: START UP
// MODE (+0x41ea19, the settings' getter: 1 MAIN, 2 SUB, else alone), the node (+0x41ea94: CAR NUMBER
// less one, 0 for MAIN) and TOTAL NODES (+0x41eaa5, the getter on the settings + 0x14, read by MAIN
// only). Linked, those three calls answer from the link instead: MAIN on cabinet 1, node k - 1,
// TOTAL NODES the count of cabinets found (LINK's, or LINK = AUTO's at the start), so that cloned
// cabinets (one save) and AUTO's numbers need nothing set in the test menu
static int __fastcall src_link_mode(void *)
{
    return wl_link_cabinet() == 1 ? 1 : 2;
}
static unsigned char __cdecl src_link_node(void)
{
    return (unsigned char)(wl_link_cabinet() - 1);
}
static int __fastcall src_link_total(void *)
{
    // LINK = AUTO's count is its maximum: the cabinets found so far (numbered from 1, no gap)
    int n = 0;
    for (int k = 1; k <= wl_link_count(); k++)
        if (wl_link_ip(k))
            n = k;
    if (n < 1)
        n = 1;
    wl_log("game: Sega Racing Classic's TOTAL NODES: %d (the cabinets linked when its link starts)", n);
    return n;
}

static int src_patch_call(ULONG_PTR at, ULONG_PTR was, void *now, const char *what)
{
    unsigned char before[5] = {0xE8}, after[5] = {0xE8};
    *(LONG *)(before + 1) = (LONG)(was - (at + 5));
    *(LONG *)(after + 1) = (LONG)((ULONG_PTR)now - (at + 5));
    return wl_patch_code((void *)at, before, after, 5, what);
}

static int src_link_assignments(void)
{
    if (!src_known_build("its GAME ASSIGNMENTS from the link"))
        return 0;
    char what[3][96];
    snprintf(what[0], sizeof what[0], "its START UP MODE: %s (the link's cabinet %d)", wl_link_cabinet() == 1 ? "MAIN" : "SUB", wl_link_cabinet());
    snprintf(what[1], sizeof what[1], "its node: %d (CAR NUMBER %d)", wl_link_cabinet() - 1, wl_link_cabinet());
    snprintf(what[2], sizeof what[2], "its TOTAL NODES: the cabinets linked when its link starts");
    return src_patch_call(0x41EA19, 0x41AFE0, (void *)src_link_mode, what[0]) && src_patch_call(0x41EA94, 0x41BAE0, (void *)src_link_node, what[1]) &&
           src_patch_call(0x41EAA5, 0x41AFE0, (void *)src_link_total, what[2]);
}

static void src_settings(void)
{
    src_amlib_messages();
    if (wl_game_option_bool("PALETTE_FIX"))
        wl_d3d9_replace_pixel_shader(g_srcPixelShader, sizeof g_srcPixelShader / sizeof g_srcPixelShader[0], g_srcPixelShaderFixed,
                                     "Sega Racing Classic's colour RAM read in the middle of its texels");
    char v[16];
    wl_game_option("DRIVE_DIP", v, sizeof v);
    src_apply_dip(v);
    wl_game_option("PANEL_SPRING", v, sizeof v);
    src_apply_panel(v);
    if (!wl_link_settings(GetModuleHandleW(NULL)))
        return;
    wl_link_virtual_net("192.168.75");
    int k = wl_link_cabinet();
    snprintf(g_linkAddress, sizeof g_linkAddress, "ip_address=192.168.75.%d", k);
    if (src_link_assignments())
        return;
    if (k == 1)
        wl_log("game: Sega Racing Classic linked, cabinet 1: its test menu's START UP MODE must be MAIN, TOTAL NODES %d", wl_link_count());
    else
        wl_log("game: Sega Racing Classic linked, cabinet %d: its test menu's START UP MODE must be SUB, CAR NUMBER %d", k, k);
}

// K.O. Drive's link (link.h, [Game.kodrive] LINK), 2 to 6 cabinets, UDP only: Sega's link library
// (+0x59e510 to +0x5a3200, "POWER-ON NETWORK TEST"), started with the network 192.168.99.0/24 and
// the port 0x6a2e (+0x59ffd0), turned over twice (+0x59eb40, +0x59f4c0): UDP 11882. Node i of
// TOTAL MACHINE n in GROUP g is 192.168.99.(1 + i + 6 (g + 2 (3 n - 6))) (+0x59e570); each node
// sends its frames to every node's UDP 11882 from a socket bound
// on any address, and knows the sender by its address. It reads LINK ID, TOTAL MACHINE and GROUP ID
// (its test menu's, in its settings: byte 0x30 the LINK ID and TOTAL MACHINE less one, 0x31 the
// group) by three functions (+0x885c0, +0x885d0, +0x885f0): they answer LINK's place less one,
// LINK's count and group A, so the test menu has nothing to set. LINK ID 0 is the race's master.
// Those addresses are LINK's PCs (wl_link_virtual_net_from), the one it asks the platform for its
// own

static char __cdecl kod_link_id(void)
{
    return (char)(wl_link_cabinet() - 1);
}

static char __cdecl kod_total(void)
{
    return (char)wl_link_count();
}

static char __cdecl kod_group(void)
{
    return 0;
}

// Its videos (title.sfd): a frame's three planes copied into three L8 textures (+0x292af0), the two
// colour ones half as wide and as high (+0x2928f5). The game counts their rows by halves, not their
// width: each row is copied twice too long, the next one covering the excess, the last one written
// past the texture. With a driver that keeps them in the process's heap (an Intel HD 4600's), it is an
// access violation in ntdll.dll as the title opens. The width halved before the two copies, in the
// place of their loop's two-byte filler
static void kod_video_planes(void)
{
    static const unsigned char was[] = {0xD1, 0xEE, 0x74, 0x28, 0x8B, 0xFF}; // shr esi, 1; je; mov edi, edi
    static const unsigned char now[] = {0xD1, 0xEE, 0x74, 0x28, 0xD1, 0xEF}; // shr edi, 1
    wl_patch_code((char *)GetModuleHandleW(NULL) + 0x292C7A, was, now, sizeof now, "K.O. Drive's videos: the colour planes copied at their own width");
}

static void kod_settings(void)
{
    kod_video_planes();
    int n = wl_link_settings(GetModuleHandleW(NULL));
    if (n < 2)
        return;
    static const unsigned char idWas[] = {0xA1, 0x3C, 0x65, 0xBC, 0x02, 0x8B, 0x48, 0x0C, 0x8A, 0x41, 0x30, 0x24, 0x0F, 0xC3};
    static const unsigned char totalWas[] = {0xA1, 0x3C, 0x65, 0xBC, 0x02, 0x8B, 0x48, 0x0C, 0x8A, 0x41, 0x30, 0xC0, 0xE8, 0x04};
    static const unsigned char groupWas[] = {0xA1, 0x3C, 0x65, 0xBC, 0x02, 0x8B, 0x48, 0x0C, 0x8A, 0x41, 0x31, 0x24, 0x0F, 0xC3};
    if (memcmp((void *)0x4885C0, idWas, sizeof idWas) || memcmp((void *)0x4885D0, totalWas, sizeof totalWas) ||
        memcmp((void *)0x4885F0, groupWas, sizeof groupWas))
    {
        wl_log("game: K.O. Drive linked, but not its known build: its test menu's LINK ID, TOTAL MACHINE and GROUP ID are left as they are");
        return;
    }
    void *unused = NULL;
    wl_hook_code((void *)0x4885C0, (void *)kod_link_id, &unused, "its LINK ID (+0x885c0): LINK's place less one");
    wl_hook_code((void *)0x4885D0, (void *)kod_total, &unused, "its TOTAL MACHINE (+0x885d0): LINK's count");
    wl_hook_code((void *)0x4885F0, (void *)kod_group, &unused, "its GROUP ID (+0x885f0): A");
    int first = 1 + 12 * (3 * n - 6); // group A's first node
    wl_link_virtual_net_from("192.168.99", first);
    int k = wl_link_cabinet();
    snprintf(g_linkAddress, sizeof g_linkAddress, "ip_address=192.168.99.%d", first + k - 1);
    wl_log("game: K.O. Drive linked: cabinet %d of %d, LINK ID %d, GROUP ID A, its address 192.168.99.%d%s", k, n, k, first + k - 1,
           k == 1 ? " (it leads the race)" : "");
}

// The billing checks ib.naominet.jp's certificate against AppUser\temp\cacert.pem (DummyCA). Made
// here, for ARStepConnect to complete even when the game skips CreateCacert after an empty
// GetTraceData. With the settings, as the write folder is known then: never in the game's when there is one
static void id_billing_certificate(void)
{
    static int done; // once: the settings may be read again (the menu's saving)
    if (done++)
        return;
    wchar_t cert[MAX_PATH], buf[MAX_PATH * 2];
    swprintf(cert, MAX_PATH, L"%sAppUser\\temp\\cacert.pem", g_dir);
    const wchar_t *at = wl_files_write_path(cert, buf, MAX_PATH * 2);
    if (at == cert) // no write folder: its folders made in the game's
    {
        const wchar_t *const folders[] = {L"AppUser", L"AppUser\\temp"};
        for (int i = 0; i < 2; i++)
        {
            wchar_t folder[MAX_PATH];
            swprintf(folder, MAX_PATH, L"%s%s", g_dir, folders[i]);
            CreateDirectoryW(folder, NULL);
        }
    }
    HANDLE h = CreateFileW(at, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return;
    static const char pem[] = "-----BEGIN CERTIFICATE-----\n"
        "MIIDOzCCAiOgAwIBAgIUdPzLk8LKLxoY/ocpIWnoKdFwvjQwDQYJKoZIhvcNAQEF\n"
        "BQAwJTEQMA4GA1UEAwwHRHVtbXlDQTERMA8GA1UECgwIRHVtbXlQS0kwHhcNMTAw\n"
        "MTAxMDAwMDAwWhcNMzcxMjMxMjM1OTU5WjAlMRAwDgYDVQQDDAdEdW1teUNBMREw\n"
        "DwYDVQQKDAhEdW1teVBLSTCCASIwDQYJKoZIhvcNAQEBBQADggEPADCCAQoCggEB\n"
        "ANWz8fErPa6zSZNWvZoR8DwqjpHpAl9c+Xakr1U8Ag00d6GJ69vQaHPPHygOuF4I\n"
        "8CK1cBX0q9d3K3iX5QGzONzAOunLw2KTocw+10dwRGQRf04f43fDkWva2lmdolkX\n"
        "g0s4N/6PsAKvv0TwEW3wNalkYeCnjDaTUzPhr9g+pbXPjmPzCZDp6QqOLYjd0iDM\n"
        "w+b2kFkRQJVSQmhKk3QILIqx1FxmPGBVOAPVGDuTP9nHDtunLs1U6YU3x3Lt+mf2\n"
        "qr5WhnJnvzCA6nDBpr0Ucx9uO6JVE+kpBKsZaEEVngL5FnFaWgnGJRyL4msp8kyl\n"
        "k/3PoRzwwsWRnD+aSH0Dtl0CAwEAAaNjMGEwDwYDVR0TAQH/BAUwAwEB/zAOBgNV\n"
        "HQ8BAf8EBAMCAQYwHQYDVR0OBBYEFKQRy8tKbIxcx6N65pnIQ8wLM6KkMB8GA1Ud\n"
        "IwQYMBaAFKQRy8tKbIxcx6N65pnIQ8wLM6KkMA0GCSqGSIb3DQEBBQUAA4IBAQAc\n"
        "HREiB/Vb6aEsNqV7K2DXSUoQYF5DT93JgDdecA6FSeS/ojtnkZX7xDKDdrpE0sG7\n"
        "XU6RxJ59cqG/px3mgnekv2Ra4B5zJe4jHvWpWAXG4QlYEk5ofX/pCYIAM+0U7+XU\n"
        "n3M1S5XoXj0DOxyM3ax9mAIhgF/2iw2WjFTRbbyeKWf5oAx+BwWCxHjyaN0EmcIM\n"
        "wYsCnlAhi6ZkHIXI7RKmT/xmKsJxhEQ/R5Eg4ISniQVS2159l5xPNrYGn2DbxIg6\n"
        "O1Cjq3yu6GNy2+024id3Wzp+BLqXD/oiAXZSxRzAYHPnbDWNFOWXS5Enh+hoqLbj\n"
        "T4bfHUnDCU4erRa51WBs\n"
        "-----END CERTIFICATE-----\n";
    DWORD wrote;
    WriteFile(h, pem, (DWORD)(sizeof pem - 1), &wrote, NULL);
    CloseHandle(h);
}

// Initial D 6, 7 and 8's battle in the shop ([Game.initiald6/7/8] LINK and CABINET, link.h): each
// cabinet its own card, 192.168.1.(10 + k) and a MAC address ending 08 + k - 1 (cabinet 1 keeps the
// card it has alone, 192.168.1.11), translated to LINK's PCs both ways. The game finds the shop's
// server box by a broadcast on 192.168.37.255 (STORE_SERVER_PORT + 10: 51457 for Initial D 8) and its
// twin seat (the pair link) on that broadcast too: it goes to the server (TITLE_HOST) and to each
// other cabinet's PC, the port as it is. Its sockets stay system.cpp's (the server's ports mapped,
// allnet.cpp's routes): only LINK's PCs are let in (wl_link_settings_peers). The cabinet's number is
// its test menu's SEAT NUMBER, which the game keeps in its backup: set to CABINET (eeprom_pair).
static void id_link_settings(void)
{
    id_billing_certificate();
#ifndef _WIN64
    if (A == &g_id8Addrs && wl_game_option_bool("FREE_PLAY_DCOIN"))
        id8_dcoin_free_play();
#endif
    int n = wl_link_settings_peers(GetModuleHandleW(NULL), "192.168.1", 11);
    if (!n)
    {
        wl_log("%s: no LINK: the cabinet plays alone, off the local network (192.168.1.11)", g_game->name);
        return;
    }
    int k = wl_link_cabinet();
    unsigned char mac[6] = {0x00, 0xD0, 0xF1, 0x01, 0x02, (unsigned char)(0x08 + k - 1)};
    wl_netenv_fake(0xC0A8010Au + (unsigned)k, 0xC0A80101, mac);
    snprintf(g_linkAddress, sizeof g_linkAddress, "ip_address=192.168.1.%d", 10 + k);
    char pcs[200];
    int at = 0;
    for (int i = 1; i <= n && at < (int)sizeof pcs - 24; i++)
    {
        char t[20];
        ULONG ip = wl_link_ip(i);
        at += snprintf(pcs + at, sizeof pcs - at, "%s%d=%s", i > 1 ? ", " : "", i, ip ? wl_ip_text(ip, t, sizeof t) : "?");
    }
    wl_log("%s: shop battle, cabinet %d of %d (%s): its card 192.168.1.%d, MAC 00:D0:F1:01:02:%02X",
           g_game->name, k, n, pcs, 10 + k, mac[5]);
    // The game's own address, which it puts in its pair packets and its twin seat sends to directly
    // (the pair is not recognised otherwise: "Connect to the pair cabinet"): the card of
    // GetAdaptersInfo in 192.168.37.0, the shop's network (and eax, edi; cmp eax, 0xC0A82500: Initial
    // D 8 +0x3b9714, 7 +0x36d644, 6 +0x34d7b4), 0.0.0.0 without one. Linked, the card is 192.168.1.(10 + k):
    // that network taken in its place
    static const unsigned char shop[7] = {0x23, 0xC7, 0x3D, 0x00, 0x25, 0xA8, 0xC0}, link[7] = {0x23, 0xC7, 0x3D, 0x00, 0x01, 0xA8, 0xC0};
    // Looked for in the exe's executable sections, each bounded by the image's size (a dumped exe's
    // header may give a SizeOfCode past what is mapped)
    unsigned char *base = (unsigned char *)GetModuleHandleW(NULL), *check = NULL;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    DWORD image = nt->OptionalHeader.SizeOfImage;
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections && !check; i++, sec++)
    {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE) || sec->VirtualAddress >= image)
            continue;
        DWORD size = sec->Misc.VirtualSize ? sec->Misc.VirtualSize : sec->SizeOfRawData;
        if (size > image - sec->VirtualAddress)
            size = image - sec->VirtualAddress;
        if (size < sizeof shop)
            continue;
        unsigned char *p = base + sec->VirtualAddress, *end = p + size - sizeof shop;
        for (; p <= end; p++)
            if (*p == 0x23 && !memcmp(p, shop, sizeof shop))
            {
                check = p;
                break;
            }
    }
    if (check)
        wl_patch_code(check, shop, link, sizeof shop, "its own address looked for in LINK's 192.168.1.0, not the shop's 192.168.37.0");
    else
        wl_log("%s: the check of its own address (192.168.37.0) not found: its twin seat may not reach it", g_game->name);
}

static const RingGame g_games[] = {
    {{L"id6_dump_.exe", L"InitialD6_GLW_RE_SBUU.exe"}, NULL, NULL, "initiald6", "Initial D Arcade Stage 6 AA", "SBUU",
     L"SBUU_Table.dat", "AAL", "NEC", "RingEdge", 1, "COM4", NULL, g_id6Inputs, ID6_COUNT, g_id6Switches, COUNT(g_id6Switches), 0, 1, NULL, 2},
    // Initial D 7 and 8: the same cabinet as 6, the JVS board through the \\.\mxjvs driver (error
    // 6401 otherwise), the card unit through picodaemon.exe (cardrw.cpp); the decrypted executables
    // first (Initial D 8's _dumped_ lacks the manifest of the VC 2008 runtime: the redumped first)
    {{L"InitialD7_GLW_RE_SBYD_dumped_.exe", L"InitialD7_GLW_RE_SBYD.exe"}, NULL, L"SBYD_Table.dat", "initiald7", "Initial D Arcade Stage 7 AAX",
     "SBYD", L"SBYD_Table.dat", "AAL", "NEC", "RingEdge", 0x100, "\\\\.\\mxjvs", "COM4", g_id6Inputs, ID6_COUNT, g_id6Switches, COUNT(g_id6Switches), 0,
     1, NULL, 2}, // link up, as Initial D 8 (the same ALL.Net library)
    {{L"InitialD8_GLW_RE_SBZZ_redumped_.exe", L"InitialD8_GLW_RE_SBZZ_redumped4k_.exe", L"InitialD8_GLW_RE_SBZZ_dumped_.exe"}, NULL,
     L"SBZZ_Table.dat", "initiald8", "Initial D Arcade Stage 8 Infinity", "SBZZ", L"SBZZ_Table.dat", "AAL", "NEC", "RingEdge", 0x100, "\\\\.\\mxjvs",
     "COM4", g_id6Inputs, ID6_COUNT, g_id6Switches, COUNT(g_id6Switches), 0, 1, NULL, 2}, // link up: ALL.Net's LINK_UP phase
    {{L"M-DriveR_RingWide.exe", L"M-DriveR_RingWide 1080P.exe", L"M-DriveR_RingWide original.exe"}, L"TestMode.exe", NULL, "kodrive", "K.O. Drive",
     "SBXA", L"..\\fs\\table\\SBXA_Table.dat", "AAM", "Supermicro", "RingWide", 1, "\\\\.\\mxjvs", "COM4", g_kodInputs, KOD_COUNT,
     g_kodSwitches, COUNT(g_kodSwitches), 1, 0, NULL, 0},
    {{L"game.exe"}, L"gametest.exe", L"SBVH_Table.dat", "ssasr", "Sonic & Sega All-Stars Racing", "SBVH", L"SBVH_Table.dat", "AAM",
     "Supermicro", "RingWide", 1, "\\\\.\\mxjvs", "COM4", g_ssrInputs, SSR_COUNT, g_ssrSwitches, COUNT(g_ssrSwitches), 1, 1, "Y:", 1},
    // Its test mode is the same program with -t
    {{L"d1a.exe"}, NULL, L"rom\\SBTN_Table.dat", "src", "Sega Racing Classic", "SBTN", L"rom\\SBTN_Table.dat", "AAL", "NEC",
     "RingEdge", 1, "COM4", NULL, g_srcInputs, SRC_COUNT, g_srcSwitches, COUNT(g_srcSwitches), 0, 0, NULL, 0},
    // No keychip table in its copies: the toolmode (use_toolmode)
    {{L"GameSampR_RingWide.exe"}, L"GameTestR_RingWide.exe", NULL, "lgs", "Let's Go Safari", "SDAX", L"SDAX_Table.dat", "AAM",
     "Supermicro", "RingWide", 1, "\\\\.\\mxjvs", "COM4", g_lgsInputs, LGS_COUNT, g_lgsSwitches, COUNT(g_lgsSwitches), 0, 0, NULL, 0},
};

int wl_game_ringedge(const wchar_t *exePath, const char **name, const char **title)
{
    const wchar_t *base = wcsrchr(exePath, L'\\');
    base = base ? base + 1 : exePath;
    wcsncpy_s(g_dir, MAX_PATH, exePath, base - exePath);
    for (int i = 0; i < COUNT(g_games) && !g_game; i++)
    {
        const RingGame *g = &g_games[i];
        int known = 0;
        for (int k = 0; k < 3; k++)
            if (g->exes[k] && !_wcsicmp(base, g->exes[k]))
                known = 1;
        int test = g->testMode && !_wcsicmp(base, g->testMode);
        wchar_t marker[MAX_PATH];
        swprintf(marker, MAX_PATH, L"%s%s", g_dir, g->marker ? g->marker : g->exes[0]);
        if ((known && !g->marker) || ((known || test) && GetFileAttributesW(marker) != INVALID_FILE_ATTRIBUTES))
            g_game = g;
    }
    if (!g_game)
        return 0;
    g_inTestProgram = g_game->testMode && !_wcsicmp(base, g_game->testMode);
    *name = g_game->name;
    *title = g_game->title;
    wl_log("game: %s (Sega %s)", *title, g_game->board);
    static char controls[96];
    int lgs = g_game->inputs == g_lgsInputs;
    snprintf(controls, sizeof controls, "Controls on JVS board, Sega %s, JVS 3.0 (%s)", lgs ? "837-14895" : "837-14572",
             !strcmp(g_game->jvsPort, "\\\\.\\mxjvs") ? "mxjvs driver" : g_game->jvsPort);
    wl_game_set_boards(controls, g_game->inputs == g_srcInputs ? "Motor board: Daytona USA's drive board (Model 2, EPR-16488A), its commands read in the game's output word, its answers on the JVS buttons"
                                 : lgs                         ? "Motor board: none, the JVS board's vibration output played as a shake"
                                                               : "Motor board: Sega-like servoboard (COM1)");
    if (!strcmp(g_game->name, "ssasr"))
    {
        wl_game_use_options("ssasr");
        // Settings.ini's SCREEN_WIDTH x SCREEN_HEIGHT (1280x720) at SCREEN_REFRESH looked for among
        // Direct3D 9's X8R8G8B8 modes (+0x2ec4): "Invalid Game Resolution" without it (vscreen.h)
        wl_vscreen_minimum(1280, 720);
        wl_game_on_settings(ssr_settings);
    }
    else if (!strcmp(g_game->name, "src"))
    {
        wl_game_use_options("src");
        wl_game_option_hooks("DRIVE_DIP", src_apply_dip, NULL);
        wl_game_option_hooks("PANEL_SPRING", src_apply_panel, NULL);
        wl_game_on_settings(src_settings);
    }
    else if (!strcmp(g_game->name, "kodrive"))
    {
        wl_game_use_options("kodrive");
        if (!g_inTestProgram)
            wl_game_on_settings(kod_settings);
    }
    else if (g_game->freePlayOption)
        wl_game_use_options("credit");

    wchar_t table[MAX_PATH];
    swprintf(table, MAX_PATH, L"%s%s", g_dir, g_game->table);
    if (GetFileAttributesW(table) == INVALID_FILE_ATTRIBUTES)
    {
        g_toolmode = 1;
        use_toolmode();
    }
    else
    {
        table_challenges_only();
        find_image_table();
    }
    int id7 = !strcmp(g_game->name, "initiald7"), id6 = !strcmp(g_game->name, "initiald6");
    if (id6 || id7 || !strcmp(g_game->name, "initiald8"))
    {
        A = id6 ? &g_id6Addrs : id7 ? &g_id7Addrs : &g_id8Addrs;
        // The game opens the PC's DirectInput game controllers itself (+0x81ea20 on Initial D 8: every one,
        // exclusively) and its keyboard, a pad of its own read next to the JVS board (+0x760b90: the buttons,
        // the d-pad, the stick): a wheel, a gamepad or vJoy counted twice, once by windowsloader's controls and
        // once by the game, and the keys bound in controls.ini as well. Its controls are the JVS board's.
        wl_dinput_hide_controllers();
        wl_dinput_quiet_keyboard();
#ifndef _WIN64
        id_race_trace();
#endif
        // Guest license (play without a card) is amUserDataRecord_Backup at 0xA0200 (Initial D 7's too:
        // amBackupRecordWriteDup -10 at each write in a smaller SRAM).
        g_sramSize = 0x100000;
        wl_log("%s: SRAM is 1 MB so the license record at 0xA0200 fits", g_game->name);
        // Not on Initial D 6: its card issue screen ends on 0xC0000417 (msvcr90's invalid parameter) with it
        if (!id6)
            wl_game_japanese_text(L"msvcr90.dll");
        if (!id6) // Initial D 6's match of that setter is another function: its card issue ends on 0xC0000417
            id8_text_ended();
        id_no_close_time();
#ifndef _WIN64
        id_fast_start();
#endif
        if (A == &g_id8Addrs)
        {
#ifndef _WIN64
            id8_glyph_guard();
#endif
        }
#ifndef _WIN64
        id_manual_gear_hook(id6, id7);
#endif
        // The cabinet in the keychip's network (keychip.appboot.networkaddr), its gateway the shop's router
        static const unsigned char mac[6] = {0x00, 0xD0, 0xF1, 0x01, 0x02, 0x08};
        wl_netenv_fake(0xC0A8010B, 0xC0A80101, mac);
        wl_allnet_start(0xC0A80101);
        wl_game_use_options("id8");
        wl_allnet_allow_artemis();
        // Store box + title: both on TITLE_HOST (ArcServer.Id8 answers UDP 51457, ALL.Net on :80)
        wl_system_broadcast_to(wl_allnet_artemis_ip);
        // The shop's battle with the other cabinets of LINK, once the options are read (its card then)
        wl_game_on_settings(id_link_settings);
        if (id7)
        {
            // Initial D 7's servers on Initial D 8's ports of the title host (open already; ArcServer
            // tells the games apart by the session's header, "SBYD"): its server box (STORE_SERVER_PORT
            // + 10), the game database it dials itself (initialD.ini USERDB_SERVER_PORT_TCP_3) and the
            // events (EVENT_SERVER_PORT_TCP_3), each with its alive check on the port above
            wl_system_port_map(32457, 51457);
            wl_system_port_map(15876, 51783);
            wl_system_port_map(15877, 51784);
            wl_system_port_map(17929, 51783);
            wl_system_port_map(17930, 51784);
            // the match server (MATCH_SERVER_PORT_TCP_3): its check sets the store network's flags
            // the ranking update wants (+8/+9), as on Initial D 8 where its server list puts it on 51783
            wl_system_port_map(7867, 51783);
            wl_system_port_map(7868, 51784);
            // the shop ranking update (UpdateRankTable) dials the server box's address on 33877 (computed by
            // the game): without an answer it waits 21 s and leaves the store network flag +0x10 down
            wl_system_port_map(33877, 51783);
        }
        if (id6)
        {
            // Initial D 6's (initialD.ini, the _0 ones it uses): the game database 12876, the events 13929,
            // the match 7766, each with its alive check above; its server box's (STORE_SERVER_PORT + 10)
            wl_system_port_map(13456, 51457);
            wl_system_port_map(12876, 51783);
            wl_system_port_map(12877, 51784);
            wl_system_port_map(13929, 51783);
            wl_system_port_map(13930, 51784);
            wl_system_port_map(7766, 51783);
            wl_system_port_map(7767, 51784);
            // its shop database (initialD.ini STORE_DB_SERVER_PORT_TCP, 11876): ArcServer's ID4/ID5 module
            // has that port and answers Initial D 6's end of race in its own way (8303, offline)
            wl_system_port_map(11876, 51783);
            wl_system_port_map(11877, 51784);
        }
        snprintf(g_linkAddress, sizeof g_linkAddress, "ip_address=192.168.1.11"); // same as wl_netenv_fake
        char to[MAX_PATH];
        WideCharToMultiByte(CP_ACP, 0, g_dir, -1, to, sizeof to, NULL, NULL);
        strcat_s(to, sizeof to, "AppUser");
        wl_files_redirect("C:\\Documents and Settings\\AppUser", to);
        id8_billing_pubkey_hook();
        id8_lan_check_hook();
        id8_auth_infra_hook();
        id8_skip_restore_hook();
        id8_net_shutdown_timeout();
        if (id6)
            id6_net_status_hook();
        id8_trace();
    }

    if (g_game->saveDrive)
    {
        char folder[MAX_PATH];
        WideCharToMultiByte(CP_ACP, 0, g_dir, -1, folder, sizeof folder, NULL, NULL);
        size_t n = strlen(folder);
        if (n && folder[n - 1] == '\\')
            folder[n - 1] = 0;
        wl_files_redirect(g_game->saveDrive, folder);
    }

    build_bios();
    // Sonic's third channel is its drift pedal (its test mode), kept on the brake binding
    if (g_game->inputs == g_ssrInputs)
        g_ssrInputs[IN_BRAKE].name = "Drift";
    wl_inputs_set_table(g_game->inputs, g_game->inputCount);
    g_jvs.port = g_game->jvsPort;
    if (lgs)
    {
        // Its board, 837-14895 in its "FE MODE" (the identity TeknoParrot gives it)
        g_jvs.id = "SEGA CORPORATION;I/O BD JVS;837-14895;1;1;FE MODE;2005/10";
        g_jvs.players = 1;
        g_jvs.switches = 14;
        g_jvs.outputs = 16;
        g_jvs.output = lgs_output;
        wl_outputs_name_lamps(NULL, g_lgsLampNames, LGS_LAMPS);
        wl_outputs_lamp_outputs(g_lgsLampOutputs, LGS_LAMPS);
    }
    if (id6 || id7 || !strcmp(g_game->name, "initiald8"))
    {
        wl_outputs_name_lamps(NULL, g_idLampNames, ID_LAMPS);
        wl_outputs_lamp_outputs(g_idLampOutputs, ID_LAMPS);
    }
    else if (!strcmp(g_game->name, "ssasr"))
    {
        wl_outputs_name_lamps(NULL, g_ssrLampNames, ID_LAMPS);
        wl_outputs_lamp_outputs(g_ssrLampOutputs, ID_LAMPS);
    }
    else if (!strcmp(g_game->name, "kodrive"))
    {
        wl_outputs_name_lamps(NULL, g_koLampNames, ID_LAMPS);
        wl_outputs_lamp_outputs(g_koLampOutputs, ID_LAMPS);
    }
    wl_jvs_register(&g_jvs);
    if (g_game->jvsPort2)
        wl_jvs_add_port(g_game->jvsPort2);
    wl_servoboard_register("COM1");
    if (g_game->freeWheelTest)
        wl_servoboard_free_wheel_test();
    wl_vdev_register(&g_sram);
    wl_vdev_register(&g_superio);
    wl_vdev_register(&g_smbus);
    wl_vdev_interface(&g_smbusInterface, g_smbus.name);
    wl_vdev_register(&g_columba);
    // 40114: Let's Go Safari asks it six times, 12 s each, before its test mode starts
    static const unsigned short ports[] = {40100, 40102, 40104, 40106, 40108, 40110, 40112, 40114};
    static const char *names[] = {"40100", "40102", "40104", "40106", "40108", "40110", "40112", "40114"};
    for (int i = 0; i < 8; i++)
        wl_pcp_serve(ports[i], names[i], pcp_answer);
    return 1;
}
