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

// Daytona USA's Model 2 drive board (model2drive.h)

#include <math.h>
#include <string.h>

#include "model2drive.h"

enum
{
    SIDE_NONE,
    SIDE_LEFT,
    SIDE_RIGHT
};

void wl_m2_board_init(WlM2Board *b)
{
    memset(b, 0, sizeof *b);
    b->on = 1;
}

// The cabinet's panel spring, -1..1 (> 0 pushing left), from the wheel's deflection (-32767..32767,
// > 0 to the right): nothing within 1500, then up to full at 15500
static double panel_spring(double deflection, double full)
{
    double a = deflection < 0 ? -deflection : deflection;
    double f = a <= 1500 ? 0 : a >= 15500 ? full : full * (a - 1500) / 14000;
    return deflection > 0 ? f : -f;
}

static void board_byte(WlM2Board *b, unsigned char c)
{
    switch (c & 0xF0)
    {
    case 0x00:
        b->on = c == 0x0A || (c & 7) >= 5;
        if (!b->on)
            b->boost = 0;
        break;
    case 0x70:
        b->boost = ((c & 0x0E) >> 1) + 2;
        break;
    case 0x10:
    case 0x20:
    case 0x30:
    case 0x40:
    case 0x50:
    case 0x60:
        b->effect = c;
        break;
    default: // the board's requests: no force
        break;
    }
}

// A centring spring's power: dead within dead steps, full at full
static int spring_power(const WlM2Board *b, int off, int dead, int full, int dip)
{
    int force = 2 * (b->effect & 7) + 4 * dip, slope = force >= 0x1E ? 3 : 2;
    if (off >= full)
        return force;
    int p = slope * (off - dead) - b->boost;
    return p < 0 ? 0 : p > force ? force : p;
}

// The wheel through the centre: ten quick swings and the springs let go, until it rests
static void track_swings(WlM2Board *b, int centre, double ms)
{
    if (centre)
    {
        if (!b->atCentre)
        {
            double out = b->tick - b->leftCentre;
            b->swings = out >= 0x31 && out <= 0x125 ? b->swings + 1 : 0;
            if (b->swings >= 10)
                b->swinging = 1;
            b->sinceCentre = 0;
        }
        b->sinceCentre += ms;
        b->away = 0;
        if (b->sinceCentre >= 0x62)
            b->swinging = b->swings = 0;
    }
    else
    {
        if (b->atCentre)
            b->leftCentre = b->tick;
        b->away += ms;
        if (b->away >= (b->swinging ? 0x5B9 : 0x125))
            b->swinging = b->swings = 0;
    }
    b->atCentre = centre;
}

// One step of the board, ms milliseconds after the last: its side and target, then its power
static void board_step(WlM2Board *b, int counts, double ms, int breakaway, int dip)
{
    b->tick += ms;
    int off = counts < 0 ? -counts : counts;
    if (off > 128)
        off = 128;
    int side = counts >= 3 ? SIDE_RIGHT : counts <= -3 ? SIDE_LEFT : SIDE_NONE;
    int base = off / 16 + breakaway + b->boost, n = b->effect & 7, dips = 4 * dip;
    int newSide = SIDE_NONE, target = 0;
    track_swings(b, side == SIDE_NONE, ms);
    int e = b->effect & 0xF8;
    if (!b->on || (b->effect & 0xF0) == 0x10)
        ;
    else if (e == 0x20)
        target = 2 * n + dips + base; // the hold: a brake, no side
    else if ((e == 0x30 || e == 0x38) && !b->swinging)
    {
        int dead = e == 0x30 ? 2 : 7, full = e == 0x30 ? 0x15 : 0x18;
        if (off > dead)
        {
            newSide = counts > 0 ? SIDE_LEFT : SIDE_RIGHT; // to the centre
            target = spring_power(b, off, dead, full, dip) + base;
        }
        else if (off >= 1)
            newSide = b->side, target = breakaway; // the centre: the side kept
    }
    else if (e == 0x40)
        newSide = side == SIDE_RIGHT ? SIDE_RIGHT : SIDE_LEFT, target = 2 * n + dips + base + 10;
    else if (e == 0x50 || e == 0x60)
        newSide = e == 0x50 ? SIDE_LEFT : SIDE_RIGHT, target = 2 * n + dips + base + 10;
    if ((e == 0x40 || e == 0x50 || e == 0x60) && b->side != SIDE_NONE && newSide != b->side)
        b->power = 0; // a push the other way starts again from nothing
    b->side = newSide;
    b->target = target < 0 ? 0 : target > 255 ? 255 : target;
    int step = (int)(ms + 0.5);
    if (b->power < b->target)
        b->power = b->power + step > b->target ? b->target : b->power + step;
    else if (b->power > b->target)
        b->power = b->power - step < b->target ? b->target : b->power - step;
}

void wl_m2_board_play(WlM2Board *b, unsigned char command, double deflection, int mirrored, double ms, int dip, int panel, double *torque,
                      double *spring, double *brake)
{
    double seen = mirrored ? -deflection : deflection;
    int counts = (int)(seen * 128 / 32767);
    // The panel spring at full strength (the board's power 63 is 1): PANEL_SPRING percent of Sega
    // Rally's strongest torque (32), which the board's start finds its breakaway against
    double panelFull = 32.0 / 63 * panel / 100;
    int breakaway = (int)ceil(panel_spring(16 * 32767.0 / 128, panelFull) * 63 - 1e-9) - 1;
    if (breakaway < 0)
        breakaway = 0;
    board_byte(b, command);
    board_step(b, counts, ms, breakaway, dip);
    int power = b->power > 0x3F ? 0x3F : b->power;
    *torque = *brake = 0;
    if (b->side != SIDE_NONE)
        *torque = power / 63.0 * (b->side == SIDE_LEFT ? 1 : -1) * (mirrored ? -1 : 1);
    else if (power > 0)
    {
        // A brake against the movement: the axis's change in a frame of the game (57.5 Hz)
        double v = ms > 0 ? (deflection - b->lastDeflection) * (1000.0 / 57.5245) / ms : 0;
        v = v < -1024 ? -1024 : v > 1024 ? 1024 : v;
        *brake = power / 63.0 * v / 1024;
    }
    b->lastDeflection = deflection;
    *spring = panel_spring(deflection, panelFull);
}
