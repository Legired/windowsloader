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

// Adrenaline Amusements PC: Need for Speed Heat Takedown (Game.exe, x64, Unity 2021.2 with Mono,
// made by Sarbakan). The boards' protocol, their identities, the dongle's answers and the strength
// of the forces come from openarcadeloader (aderumier, GPL v3, crates/payload-adrenaline at
// 3aa3c06), checked against the game's own assemblies.
//
// - Four boards, each on a serial port of its own: the steering board (the wheel, its motor, the
//   pedals, the nitro, the operator's keys, the coin counter), two for the LED strips and the
//   spotlight's. The game has no fixed port: it tries every port of Windows' list
//   (HARDWARE\DEVICEMAP\SERIALCOMM) but COM1 until the board it wants gives its identity, each of
//   its managers on its own, so a port already open must be refused as a real one is. The
//   spotlight is looked for only once both strips' boards are found.
// - A frame: FE, 0, the command, the payload's length (16 bits), the payload, a sum that makes the
//   exclusive or of the whole 0. The board doubles every FE after the first; the game only its sum's.
// - The game sends no force: the board makes them from the car's state. They are remade here from
//   that state, by openarcadeloader's estimates: the real firmware is not known.
// - The motion seat's board is not emulated: the game does without it.
// - The Matrix dongle, asked through matrix64.dll: only its presence counts for this game.

#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#include "ffb.h"
#include "game.h"
#include "hooks.h"
#include "inputs.h"
#include "lang.h"
#include "log.h"
#include "outputs.h"
#include "vdev.h"

enum
{
    IN_STEERING,
    IN_GAS,
    IN_BRAKE,
    IN_NITRO,
    IN_COIN,
    IN_KEYS, // the operator's keys, in g_keyBits' order
    IN_COUNT = IN_KEYS + 4
};

static WlInput g_inputs[IN_COUNT] = {
    {"Steering", "P1_Steer", WL_INPUT_AXIS, 0, 65534, 32767},
    {"Accelerator", "P1_Gas", WL_INPUT_ANALOG, 0, 65535, 0},
    {"Brake", "P1_Brake", WL_INPUT_ANALOG, 0, 65535, 0},
    {"Boost", "Nitro", WL_INPUT_SWITCH, 0, 1, 0},
    {"Coin", "P1_Coin", WL_INPUT_SWITCH, 0, 1, 0},
    {"Test", "Test", WL_INPUT_SWITCH, 0, 1, 0},
    {"Service", "P1_Service", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuUp", "SelectUp", WL_INPUT_SWITCH, 0, 1, 0},
    {"MenuDown", "SelectDown", WL_INPUT_SWITCH, 0, 1, 0},
};
static const unsigned char g_keyBits[IN_COUNT - IN_KEYS] = {1, 4, 8, 2}; // operator, select, up, down

// ------------------------------------------------------------------------------
// A board: its frames gathered from the game's writes, its answers kept until read
// ------------------------------------------------------------------------------

#define FRAME_START 0xFE
#define FRAME_MAX (5 + 0xFFFF + 2) // the start, the header, the longest payload, the sum written twice

struct Board
{
    int card; // its number among those of its kind
    void (*command)(Board *b, int cmd, const unsigned char *payload, int length);
    SRWLOCK lock;
    unsigned char in[FRAME_MAX];
    int inLength;
    unsigned char out[1024];
    int outLength;
    int logged;
};

static void board_send(Board *b, int cmd, const void *payload, int length)
{
    unsigned char frame[2 * (5 + 64)];
    unsigned char sum = FRAME_START;
    int n = 0;
    frame[n++] = FRAME_START;
    for (int i = 0; i < 5 + length; i++)
    {
        unsigned char c = i == 0 ? 0 : i == 1 ? (unsigned char)cmd : i == 2 ? (unsigned char)length : i == 3 ? 0
                          : i < 4 + length ? ((const unsigned char *)payload)[i - 4] : sum;
        sum ^= c;
        frame[n++] = c;
        if (c == FRAME_START)
            frame[n++] = c;
    }
    if (b->outLength + n > (int)sizeof b->out) // nobody reads: the oldest answers are of no use
        b->outLength = 0;
    memcpy(b->out + b->outLength, frame, n);
    b->outLength += n;
}

// The frames complete in b->in, played; the rest stays for the next write
static void board_frames(Board *b)
{
    int at = 0;
    while (at < b->inLength)
    {
        const unsigned char *f = b->in + at;
        int left = b->inLength - at;
        if (f[0] != FRAME_START)
        {
            at++;
            continue;
        }
        if (left < 5)
            break;
        int length = f[3] | f[4] << 8, size = 5 + length + 1;
        if (left < size || (f[size - 1] == FRAME_START && left < size + 1))
            break;
        unsigned char sum = 0;
        for (int i = 0; i < size; i++)
            sum ^= f[i];
        if (sum)
        {
            if (b->logged++ < 20)
                wl_log_hex("adrenaline: a frame with a wrong sum, left out:", f, size < 32 ? size : 32);
            at++; // its FE may not have been a start
            continue;
        }
        b->command(b, f[2], f + 5, length);
        at += f[size - 1] == FRAME_START ? size + 1 : size;
    }
    memmove(b->in, b->in + at, b->inLength - at);
    b->inLength -= at;
}

static BOOL board_write(Board *b, const void *buffer, DWORD size, DWORD *written)
{
    const unsigned char *p = (const unsigned char *)buffer;
    *written = size;
    AcquireSRWLockExclusive(&b->lock);
    while (size)
    {
        DWORD n = (DWORD)(sizeof b->in - b->inLength);
        if (n > size)
            n = size;
        memcpy(b->in + b->inLength, p, n);
        b->inLength += n;
        p += n;
        size -= n;
        board_frames(b);
        if (b->inLength == (int)sizeof b->in)
            b->inLength = 0;
    }
    ReleaseSRWLockExclusive(&b->lock);
    return TRUE;
}

static BOOL board_read(Board *b, void *buffer, DWORD size, DWORD *read)
{
    AcquireSRWLockExclusive(&b->lock);
    DWORD n = (DWORD)b->outLength < size ? (DWORD)b->outLength : size;
    memcpy(buffer, b->out, n);
    memmove(b->out, b->out + n, b->outLength - n);
    b->outLength -= n;
    ReleaseSRWLockExclusive(&b->lock);
    *read = n;
    return TRUE;
}

static DWORD board_waiting(Board *b)
{
    AcquireSRWLockExclusive(&b->lock);
    DWORD n = b->outLength;
    ReleaseSRWLockExclusive(&b->lock);
    return n;
}

static DWORD board_modem(void)
{
    return MS_CTS_ON | MS_DSR_ON;
}

// ------------------------------------------------------------------------------
// The steering board
// ------------------------------------------------------------------------------

enum
{
    CMD_IDENTITY = 1,
    EVENT_KEYS = 10,
    EVENT_COIN = 11,
    EVENT_POSITION = 14,
    CMD_WHEEL_ON = 16,
    CMD_WHEEL_OFF = 17,
    CMD_CAR = 19,
    CMD_FORCE_FACTOR = 20,
    CMD_ERROR = 30,
    CMD_NITRO_LAMP = 31
};

#define HIT_MS 250  // how long a hit's shake lasts
#define SIDE_MS 120 // how long a push from the side lasts: the game tells it for one step only

static struct
{
    int on;                // the motor, between CMD_WHEEL_ON and CMD_WHEEL_OFF
    double factor, speed;  // 0..1
    double shake;          // drifting or off the road, 0..1
    int shakeMs;           // its period
    double hit, side;      // the last ones: 0..1, and -1..1 (> 0 to the right)
    ULONGLONG hitAt, sideAt;
} g_car;
static int g_nitroLamp = -1;

static double fading(double value, ULONGLONG at, int ms)
{
    ULONGLONG age = GetTickCount64() - at;
    return age < (ULONGLONG)ms ? value * (1.0 - (double)age / ms) : 0;
}

static float float_at(const unsigned char *payload, int length, int at)
{
    float f = 0;
    if (at + 4 <= length)
        memcpy(&f, payload + at, 4);
    return isfinite(f) ? f : 0;
}

static double held(double v, double low, double high)
{
    return v < low ? low : v > high ? high : v;
}

static void steering_forces(void)
{
    if (!g_car.on)
    {
        wl_ffb_set_parts(0, 0, 0, 0);
        wl_ffb_set_effects(0, 0, 0);
        return;
    }
    double hit = fading(g_car.hit, g_car.hitAt, HIT_MS);
    wl_ffb_set_parts(-fading(g_car.side, g_car.sideAt, SIDE_MS), 0, 0, 0); // > 0 pushes to the left
    // The spring and the shake are the wheel's own effects, as they were the board's: a spring
    // made of the game's 15 ms steps would answer the hand late. By steps of 2 %: the speed changes
    // all the time, and each change is an effect sent again to the wheel
    double spring = floor(50 * (0.25 + 0.5 * g_car.speed) * g_car.factor + 0.5) / 50;
    double shake = floor(50 * (hit > g_car.shake ? hit : g_car.shake) + 0.5) / 50;
    wl_ffb_set_effects(spring, shake, g_car.shakeMs);
}

static void steering_command(Board *b, int cmd, const unsigned char *p, int length)
{
    static const unsigned char identity[6] = {5, 35, 1, 0, 1, 0}; // firmware 5.35 (another is updated), hardware 1.0, product 1
    static const unsigned char noError[2] = {0, 0};
    switch (cmd)
    {
    case CMD_IDENTITY:
        wl_log("adrenaline: the game found the steering board");
        board_send(b, cmd, identity, sizeof identity);
        break;
    case CMD_ERROR:
        board_send(b, cmd, noError, sizeof noError);
        break;
    case CMD_WHEEL_ON:
    case CMD_WHEEL_OFF:
        if (g_car.on != (cmd == CMD_WHEEL_ON))
            wl_log("adrenaline: the wheel's motor %s", cmd == CMD_WHEEL_ON ? "on" : "off");
        g_car.on = cmd == CMD_WHEEL_ON;
        // A race left in the middle does not say that its shake ends: it would go on in the menus
        if (!g_car.on)
            g_car.speed = g_car.shake = g_car.hit = g_car.side = 0;
        steering_forces();
        board_send(b, cmd, NULL, 0);
        break;
    case CMD_CAR: // each step of a race; the game waits for no answer
    {
        double hit = held(fabs(float_at(p, length, 4)) / 11, 0, 1), side = held(float_at(p, length, 8) / 20, -1, 1);
        double hz = float_at(p, length, 12);
        int shaking = length >= 24 && (p[22] || p[23]);
        g_car.speed = held(float_at(p, length, 0), 0, 1);
        g_car.shake = shaking ? held(4 * float_at(p, length, 16), 0, 1) : 0;
        g_car.shakeMs = hz >= 1 ? (int)(1000 / hz) : 33;
        // A step without a hit does not end the one before
        if (hit > fading(g_car.hit, g_car.hitAt, HIT_MS))
            g_car.hit = hit, g_car.hitAt = GetTickCount64();
        if (fabs(side) > fabs(fading(g_car.side, g_car.sideAt, SIDE_MS)))
            g_car.side = side, g_car.sideAt = GetTickCount64();
        steering_forces();
        break;
    }
    case CMD_FORCE_FACTOR: // no answer either
        g_car.factor = held(float_at(p, length, 0), 0, 1);
        break;
    case CMD_NITRO_LAMP:
        wl_outputs_value(g_nitroLamp, length > 0 && p[0]);
        board_send(b, cmd, NULL, 0);
        break;
    default:
        if (b->logged++ < 20)
            wl_log("adrenaline: steering board, command %d (%d bytes) only acknowledged", cmd, length);
        board_send(b, cmd, NULL, 0);
    }
}

static Board g_steering = {0, steering_command, SRWLOCK_INIT};

// What the board sends by itself: the wheel and the pedals all the time, the keys and the coins
// when they change. The game reads a port until it is empty: a new position each time it asked
// would keep it there for ever
static void steering_events(void)
{
    static LARGE_INTEGER last, frequency;
    static int keysWas, coinWas;
    static unsigned short coins;
    LARGE_INTEGER now;
    if (!frequency.QuadPart)
        QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&now);
    if (now.QuadPart - last.QuadPart < frequency.QuadPart / 125)
        return;
    last = now;

    struct
    {
        float wheel, gas, brake; // -1..1 (right end), 0..1
        unsigned char buttons;
    } position;
    position.wheel = (float)((wl_input_get(&g_inputs[IN_STEERING]) - 32767) / 32767.0);
    position.gas = (float)(wl_input_get(&g_inputs[IN_GAS]) / 65535.0);
    position.brake = (float)(wl_input_get(&g_inputs[IN_BRAKE]) / 65535.0);
    position.buttons = (unsigned char)((wl_input_get(&g_inputs[IN_NITRO]) ? 1 : 0) | (position.brake > 0.5f ? 2 : 0));
    board_send(&g_steering, EVENT_POSITION, &position, 13);

    int keys = 0, coin = wl_input_get(&g_inputs[IN_COIN]) != 0;
    for (int i = 0; i < IN_COUNT - IN_KEYS; i++)
        if (wl_input_get(&g_inputs[IN_KEYS + i]))
            keys |= g_keyBits[i];
    if (keys != keysWas)
    {
        unsigned char event[4] = {0, 0, (unsigned char)keys, 0};
        board_send(&g_steering, EVENT_KEYS, event, sizeof event);
        keysWas = keys;
    }
    if (coin && !coinWas)
    {
        coins++;
        unsigned char event[4] = {0, 0, (unsigned char)coins, (unsigned char)(coins >> 8)};
        board_send(&g_steering, EVENT_COIN, event, sizeof event);
    }
    coinWas = coin;
    steering_forces(); // the hits fade between two steps of the car
}

static BOOL steering_write(const void *buffer, DWORD size, DWORD *written, LONGLONG)
{
    return board_write(&g_steering, buffer, size, written);
}

static BOOL steering_read(void *buffer, DWORD size, DWORD *read, LONGLONG)
{
    return board_read(&g_steering, buffer, size, read);
}

static DWORD steering_waiting(void)
{
    AcquireSRWLockExclusive(&g_steering.lock);
    if (!g_steering.outLength)
        steering_events();
    ReleaseSRWLockExclusive(&g_steering.lock);
    return board_waiting(&g_steering);
}

// ------------------------------------------------------------------------------
// The LED strips' board and the spotlight's: their colours are network outputs
// ------------------------------------------------------------------------------

#define STRIP_BOARDS 2
#define STRIPS 8
#define STRIP_PIXELS 400
static int g_stripValue[STRIP_BOARDS][STRIPS][3], g_stripPower[STRIP_BOARDS][2], g_spotValue[3], g_spotChaser = -1;

static void strips_command(Board *b, int cmd, const unsigned char *p, int length)
{
    static const unsigned char identity[6] = {9, 0, 1, 0, 6, 0}; // firmware 9 (from 10 on a pixel has a fourth byte), product 6
    const unsigned char info[5] = {(unsigned char)(14 - b->card), 0, STRIPS, STRIP_PIXELS & 0xFF, STRIP_PIXELS >> 8}; // the card counted down from 14, 12 V there
    static unsigned char power[STRIP_BOARDS][2];
    switch (cmd)
    {
    case 1:
        wl_log("adrenaline: the game found the LED strips' board %d", b->card + 1);
        board_send(b, cmd, identity, sizeof identity);
        break;
    case 5:
        board_send(b, cmd, info, sizeof info);
        break;
    case 2: // strips: their number, their count of pixels (16 bits), the pixels. One colour for each: their mean
        for (int at = 0; at + 3 <= length;)
        {
            int strip = p[at], count = p[at + 1] | p[at + 2] << 8;
            static int seen[STRIP_BOARDS];
            if (strip < 31 && !(seen[b->card] >> strip & 1))
            {
                seen[b->card] |= 1 << strip;
                wl_log("adrenaline: LED strips' board %d, strip %d of %d pixels", b->card + 1, strip + 1, count);
            }
            unsigned sum[3] = {0, 0, 0};
            at += 3;
            if (count > (length - at) / 3)
                count = (length - at) / 3;
            for (int i = 0; i < 3 * count; i++)
                sum[i % 3] += p[at + i];
            at += 3 * count;
            if (strip < STRIPS && count)
                for (int c = 0; c < 3; c++)
                    wl_outputs_value(g_stripValue[b->card][strip][c], sum[c] / count);
        }
        board_send(b, cmd, NULL, 0);
        break;
    case 6:
        for (int i = 0; i < 2; i++)
        {
            power[b->card][i] = i < length ? p[i] : 0;
            wl_outputs_value(g_stripPower[b->card][i], power[b->card][i] != 0);
        }
        board_send(b, cmd, NULL, 0);
        break;
    case 7:
        board_send(b, cmd, power[b->card], 2);
        break;
    default:
        if (b->logged++ < 20)
            wl_log("adrenaline: LED strips' board, command %d (%d bytes) only acknowledged", cmd, length);
        board_send(b, cmd, NULL, 0);
    }
}

static void spotlight_command(Board *b, int cmd, const unsigned char *p, int length)
{
    static const unsigned char identity[6] = {1, 0, 1, 0, 25, 0}; // product 25
    static const unsigned char card = 1;                          // the game's 0
    switch (cmd)
    {
    case 1:
        wl_log("adrenaline: the game found the spotlight's board");
        board_send(b, cmd, identity, sizeof identity);
        break;
    case 2:
        board_send(b, cmd, &card, 1);
        break;
    case 3:
        for (int c = 0; c < 3; c++)
            wl_outputs_value(g_spotValue[c], c < length ? p[c] : 0);
        board_send(b, cmd, NULL, 0);
        break;
    case 4:
        wl_outputs_value(g_spotChaser, length > 0 && p[0]);
        board_send(b, cmd, NULL, 0);
        break;
    default:
        if (b->logged++ < 20)
            wl_log("adrenaline: spotlight's board, command %d (%d bytes) only acknowledged", cmd, length);
        board_send(b, cmd, NULL, 0);
    }
}

static Board g_strips[STRIP_BOARDS] = {{0, strips_command, SRWLOCK_INIT}, {1, strips_command, SRWLOCK_INIT}};
static Board g_spotlight = {0, spotlight_command, SRWLOCK_INIT};

template <int card> static BOOL strips_write(const void *buffer, DWORD size, DWORD *written, LONGLONG)
{
    return board_write(&g_strips[card], buffer, size, written);
}

template <int card> static BOOL strips_read(void *buffer, DWORD size, DWORD *read, LONGLONG)
{
    return board_read(&g_strips[card], buffer, size, read);
}

template <int card> static DWORD strips_waiting(void)
{
    return board_waiting(&g_strips[card]);
}

static BOOL spotlight_write(const void *buffer, DWORD size, DWORD *written, LONGLONG)
{
    return board_write(&g_spotlight, buffer, size, written);
}

static BOOL spotlight_read(void *buffer, DWORD size, DWORD *read, LONGLONG)
{
    return board_read(&g_spotlight, buffer, size, read);
}

static DWORD spotlight_waiting(void)
{
    return board_waiting(&g_spotlight);
}

static const WlVirtualDevice g_steeringPort = {"COM3", NULL, steering_read, steering_write, board_modem, steering_waiting, 1};
static const WlVirtualDevice g_stripsPort[STRIP_BOARDS] = {
    {"COM4", NULL, strips_read<0>, strips_write<0>, board_modem, strips_waiting<0>, 1},
    {"COM5", NULL, strips_read<1>, strips_write<1>, board_modem, strips_waiting<1>, 1}};
static const WlVirtualDevice g_spotlightPort = {"COM6", NULL, spotlight_read, spotlight_write, board_modem, spotlight_waiting, 1};

static void lights_declare(void)
{
    static const char *const letter[3] = {"r", "g", "b"}, *const colour[3] = {WL_N("rouge"), WL_N("vert"), WL_N("bleu")};
    char name[32], about[128];
    g_nitroLamp = wl_outputs_declare_value("LampBoost", "bit (0/1)", wl_tr("Lampe du bouton NITRO"));
    for (int c = 0; c < 3; c++)
    {
        snprintf(name, sizeof name, "LampSpotlight_%s", letter[c]);
        snprintf(about, sizeof about, wl_tr("Projecteur, %s, 0 éteint à 255"), wl_tr(colour[c]));
        g_spotValue[c] = wl_outputs_declare_value(name, wl_tr("intensité (0-255)"), about);
    }
    g_spotChaser = wl_outputs_declare_value("LampSpotlightChaser", "bit (0/1)", wl_tr("Projecteur : son défilement"));
    for (int s = 0; s < STRIP_BOARDS * STRIPS; s++)
        for (int c = 0; c < 3; c++)
        {
            snprintf(name, sizeof name, "LampStrip%d_%s", s + 1, letter[c]);
            snprintf(about, sizeof about, wl_tr("Bande de LED %d, %s : la moyenne de ses points, 0 éteints à 255"), s + 1, wl_tr(colour[c]));
            g_stripValue[s / STRIPS][s % STRIPS][c] = wl_outputs_declare_value(name, wl_tr("intensité (0-255)"), about);
        }
    for (int i = 0; i < 2 * STRIP_BOARDS; i++)
    {
        snprintf(name, sizeof name, "LampStripPower%d", i + 1);
        snprintf(about, sizeof about, wl_tr("Cartes des bandes de LED : la sortie 12 V %d"), i + 1);
        g_stripPower[i / 2][i % 2] = wl_outputs_declare_value(name, "bit (0/1)", about);
    }
}

// ------------------------------------------------------------------------------
// The Matrix dongle (matrix64.dll)
// ------------------------------------------------------------------------------

static short __stdcall matrix_ok(void)
{
    return 0;
}

static int __stdcall matrix_api_version(void)
{
    return 0x20007;
}

static short __stdcall matrix_find(void)
{
    return 1; // the port of the first one
}

static int __stdcall matrix_version(short, short)
{
    return 0x2003C;
}

static short __stdcall matrix_count(short)
{
    return 1;
}

static int __stdcall matrix_serial(int, short, short)
{
    return 0x57414C;
}

static short __stdcall matrix_read(int, int *data, short count, short, short)
{
    if (data && count > 0)
        memset(data, 0, count * sizeof *data);
    return count;
}

// The dongle's own cipher and its key are not known: XTEA with openarcadeloader's key, so that what
// the game enciphers in one run is read back in the next
static const unsigned g_matrixKey[4] = {0x57414C20, 0x4D617472, 0x69782044, 0x6F6E676C};

static short __stdcall matrix_encrypt(int, unsigned *v, short, short)
{
    if (!v)
        return -1;
    unsigned sum = 0;
    for (int i = 0; i < 32; i++)
    {
        v[0] += ((v[1] << 4 ^ v[1] >> 5) + v[1]) ^ (sum + g_matrixKey[sum & 3]);
        sum += 0x9E3779B9;
        v[1] += ((v[0] << 4 ^ v[0] >> 5) + v[0]) ^ (sum + g_matrixKey[sum >> 11 & 3]);
    }
    return 0;
}

static short __stdcall matrix_decrypt(int, unsigned *v, short, short)
{
    if (!v)
        return -1;
    unsigned sum = 0x9E3779B9u * 32;
    for (int i = 0; i < 32; i++)
    {
        v[1] -= ((v[0] << 4 ^ v[0] >> 5) + v[0]) ^ (sum + g_matrixKey[sum >> 11 & 3]);
        sum -= 0x9E3779B9;
        v[0] -= ((v[1] << 4 ^ v[1] >> 5) + v[1]) ^ (sum + g_matrixKey[sum & 3]);
    }
    return 0;
}

static const WlVirtualDllFunction g_matrix[] = {
    {"Init_MatrixAPI", 0, (void *)matrix_ok},
    {"Release_MatrixAPI", 0, (void *)matrix_ok},
    {"GetVersionAPI", 0, (void *)matrix_api_version},
    {"Dongle_Find", 0, (void *)matrix_find},
    {"Dongle_Version", 0, (void *)matrix_version},
    {"Dongle_Count", 0, (void *)matrix_count},
    {"Dongle_ReadSerNr", 0, (void *)matrix_serial},
    {"Dongle_ReadData", 0, (void *)matrix_read},
    {"Dongle_EncryptData", 0, (void *)matrix_encrypt},
    {"Dongle_DecryptData", 0, (void *)matrix_decrypt},
};

int wl_game_adrenaline(const wchar_t *exePath, const char **name, const char **title)
{
    const wchar_t *base = wcsrchr(exePath, L'\\');
    base = base ? base + 1 : exePath;
    if (_wcsicmp(base, L"Game.exe"))
        return 0;
    // Other games have that program's name: told by its plugins, the dongle's beside the sound's
    wchar_t beside[MAX_PATH];
    for (int i = 0; i < 2; i++)
    {
        swprintf(beside, MAX_PATH, L"%.*sGame_Data\\%s", (int)(base - exePath), exePath,
                 i ? L"Plugins\\x86_64\\matrix64.dll" : L"Managed\\SBK.LEDSystem.LEDControllerLib.dll");
        if (GetFileAttributesW(beside) == INVALID_FILE_ATTRIBUTES)
            return 0;
    }
    *name = "nfsheat";
    *title = "Need for Speed Heat Takedown";
    wl_log("game: %s (Adrenaline Amusements PC, Unity)", *title);
    wl_game_set_boards("Controls on Sarbakan's steering board (COM3)", "Motor board: Sarbakan's steering board (COM3, the forces made from the car's state)");
    wl_inputs_set_table(g_inputs, IN_COUNT);
    g_car.factor = 1;

    wl_vdev_register(&g_steeringPort);
    wl_vdev_label("COM3", WL_N("Carte du volant"));
    wl_vdev_register(&g_stripsPort[0]);
    wl_vdev_label("COM4", WL_N("Carte des bandes de LED"));
    wl_vdev_register(&g_stripsPort[1]);
    wl_vdev_label("COM5", WL_N("Carte des bandes de LED"));
    wl_vdev_register(&g_spotlightPort);
    wl_vdev_label("COM6", WL_N("Carte du projecteur"));
    lights_declare();
    // The PC's own ports are not in that list: the game would write to whatever is on them
    static const WlRegValue ports[] = {{"\\Device\\Serial2", REG_SZ, "COM3", 0},
                                       {"\\Device\\Serial3", REG_SZ, "COM4", 0},
                                       {"\\Device\\Serial4", REG_SZ, "COM5", 0},
                                       {"\\Device\\Serial5", REG_SZ, "COM6", 0}};
    wl_registry_add_key("HARDWARE\\DEVICEMAP", NULL, 0);
    wl_registry_add_key("HARDWARE\\DEVICEMAP\\SERIALCOMM", ports, 4);
    wl_system_virtual_dll("matrix64.dll", g_matrix, sizeof g_matrix / sizeof g_matrix[0]);
    return 1;
}
