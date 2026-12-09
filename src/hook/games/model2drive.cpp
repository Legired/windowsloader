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

// Daytona USA's Model 2 drive board (model2drive.h). The program's simulation below (the
// interrupt, the calibration, the commands, the springs and pushes, the ramp) is Supermodel's
// CDaytonaProgram (Src/Model2/ClutchProgramSim.cpp, njz3's Supermodel fork, dev/ffbedition;
// Copyright 2003-2026 The Supermodel Team, GPL v3 or later), its class made a C structure. Two
// changes, marked: the forces start on, and a failed calibration keeps them.

#include <math.h>
#include <string.h>

#include "log.h"
#include "model2drive.h"

// ------------------------------------------------------------------------------
// EPR-16488A (from Supermodel's ClutchProgramSim.cpp, CDaytonaProgram)
// ------------------------------------------------------------------------------

// The interrupt timer's period (Z80 cycles, 4 MHz)
#define PERIOD 4096

enum
{
    STEP_BOOT,
    STEP_PRE1,
    STEP_PRE2,
    STEP_DOWN,
    STEP_MID1,
    STEP_MID2,
    STEP_UP,
    STEP_END1,
    STEP_END2,
    STEP_RUNNING
};

static uint8_t distance(uint8_t a, uint8_t b)
{
    return a >= b ? (uint8_t)(a - b) : (uint8_t)(b - a);
}

static void prog_reset(WlM2Program *s, uint8_t dsw1)
{
    memset(s, 0, sizeof *s);
    s->dip = dsw1;
    s->reply = 0xFF;
    s->port46 = s->shown46 = 0xFF;
    s->port23 = s->shown23 = 0xFF;
    s->step = STEP_BOOT;
    // windowsloader: the forces on from the start (the game's command is read every few
    // milliseconds, a 0x0A followed by an effect within one may be missed)
    s->enabled = 1;
}

static void queue_write(WlM2Program *s, int64_t at, uint8_t port, uint8_t value)
{
    if (s->writes == 4)
        return;
    s->write[s->writes].at = at;
    s->write[s->writes].port = port;
    s->write[s->writes].value = value;
    s->writes++;
}

// The calibration's motor writes (065E): power D, a way or none
static void out(WlM2Program *s, uint8_t power, uint8_t way)
{
    uint8_t v = (uint8_t)~power;
    if (way == 1)
        v &= 0x7F;
    else if (way == 2)
        v &= 0xBF;
    s->port46 = v;
}

static uint8_t dip_power(const WlM2Program *s)
{
    return (uint8_t)(((~s->dip) & 7) * 4);
}

static void wait_step(WlM2Program *s, uint8_t next)
{
    s->step = next;
    s->wait = 976;
}

static void done(WlM2Program *s)
{
    s->ready = 1;
    s->step = STEP_RUNNING;
    s->ticks = 0;
}

// DIP switch 4 ON (or the calibration failed): breakaway 5, the centre never set (00)
static void skip(WlM2Program *s)
{
    s->port46 = 0xFF;
    s->breakaway = 5;
    s->dipPower = dip_power(s);
    done(s);
}

// The main program after interrupt 1 and after each step's 976 interrupts (calibrate, 05AA)
static void calibrate(WlM2Program *s)
{
    if (s->step == STEP_BOOT)
    {
        uint8_t t = (uint8_t)((~s->dip) & 0xC0);
        if (t == 0x40 || t == 0x80)
        {
            s->testMode = 1;
            s->port23 = 0x55;
            return;
        }
        if ((s->dip & 0x08) == 0)
        {
            skip(s);
            return;
        }
        out(s, 1, 0);
        wait_step(s, STEP_PRE1);
        return;
    }
    if (--s->wait != 0)
        return;
    switch (s->step)
    {
    case STEP_PRE1:
        out(s, 0, 0);
        wait_step(s, STEP_PRE2);
        break;
    case STEP_PRE2:
        s->centre = 0x80; // assumed, never measured
        s->power = 1;
        out(s, s->power, 1);
        wait_step(s, STEP_DOWN);
        break;
    case STEP_DOWN:
        if (s->wheel < (uint8_t)(s->centre - 0x10))
        {
            s->breakawayDown = s->power;
            out(s, 1, 0);
            wait_step(s, STEP_MID1);
        }
        else if (++s->power >= 0x3F)
        {
            // windowsloader: the program stops driving the motor for good (E000); here the forces
            // are kept, with the breakaway of switch 4 ON
            s->calibFailed = 2;
            skip(s);
        }
        else
        {
            out(s, s->power, 1);
            wait_step(s, STEP_DOWN);
        }
        break;
    case STEP_MID1:
        out(s, 0, 0);
        wait_step(s, STEP_MID2);
        break;
    case STEP_MID2:
        s->power = 1;
        out(s, s->power, 2);
        wait_step(s, STEP_UP);
        break;
    case STEP_UP:
        if (s->wheel >= (uint8_t)(s->centre + 0x10))
        {
            s->breakaway = (uint8_t)(((uint8_t)(s->breakawayDown + s->power) >> 1) - 1);
            out(s, 1, 0);
            wait_step(s, STEP_END1);
        }
        else if (++s->power >= 0x3F)
        {
            s->calibFailed = 2; // windowsloader: as above
            skip(s);
        }
        else
        {
            out(s, s->power, 2);
            wait_step(s, STEP_UP);
        }
        break;
    case STEP_END1:
        out(s, 0, 0);
        wait_step(s, STEP_END2);
        break;
    case STEP_END2:
        s->dipPower = dip_power(s);
        done(s);
        break;
    default:
        break;
    }
}

// A byte counts once read the same at two interrupts in a row, then at every interrupt while it stays (0520)
static void receive_command(WlM2Program *s, uint8_t v)
{
    if (v != s->cmdRx)
    {
        s->cmdRx = v;
        return;
    }
    uint8_t r = v;
    if ((v & 0xF0) == 0x00)
    {
        if (v == 0x0A || (v & 7) >= 5)
            s->enabled = 1;
        else
        {
            s->enabled = 0;
            s->boost = 0;
        }
    }
    else if ((v & 0xF0) == 0xF0)
    {
    }
    else if (v >= 0x80)
    {
        if (v == 0x80 || v == 0x83)
            r = s->wheel;
        else if (v == 0x81)
            r = 0xFF;
        else if (v == 0x82)
            r = s->dip;
    }
    else if ((v & 0xF0) == 0x70)
        s->boost = (uint8_t)(((v & 0x0E) >> 1) + 2);
    else
        s->effect = v;
    s->reply = r;
    s->port23 = r;
}

// Centre +-2: side 0; below: 1; above: 2 (027D)
static void find_side(WlM2Program *s)
{
    s->offCentre = distance(s->wheel, s->centre);
    uint8_t a = (uint8_t)(s->centre + 2);
    if (a < s->wheel)
        s->side = 2;
    else if ((uint8_t)(a - 5) < s->wheel)
        s->side = 0;
    else
        s->side = 1;
}

static void reset_swings(WlM2Program *s)
{
    s->oscillating = 0;
    s->swings = 0;
    s->ticks = 0;
}

// The oscillation detector (02A6): ten returns to the centre after 48 to 291 interrupts away, and the
// centring springs stop pushing outside their dead zone
static void detect_swings(WlM2Program *s)
{
    if (s->side != 0)
    {
        uint16_t limit = s->oscillating ? 0x05B9 : 0x0125;
        if (s->ticks >= limit)
            reset_swings(s);
        return;
    }
    if (s->ticks == 1)
    {
        s->centredFor++;
        if (s->centredFor < 0x62)
            s->ticks = 0;
        else
            reset_swings(s);
        return;
    }
    s->centredFor = 0;
    if (s->oscillating)
    {
        s->ticks = 0;
        return;
    }
    if (s->ticks < 0x31 || s->ticks >= 0x125)
    {
        reset_swings(s);
        return;
    }
    if (++s->swings >= 0x0A)
        s->oscillating = 1;
    s->ticks = 0;
}

static uint8_t strength(const WlM2Program *s)
{
    return (uint8_t)((s->effect & 7) * 2 + s->dipPower);
}

// The centre zone of the springs: the way kept until the wheel is exactly at the centre, the breakaway's power
static uint8_t zone(WlM2Program *s)
{
    if (s->way != 0 && s->offCentre < 1)
        s->way = 0;
    return s->breakaway;
}

// A centring spring: from the dead zone dz, a slope of 2 (3 from strength 1E), full strength from `full`
static uint8_t spring(WlM2Program *s, uint8_t dz, uint8_t full)
{
    uint8_t st = strength(s);
    uint8_t slope = st >= 0x1E ? 3 : 2;
    uint8_t a;
    if (s->offCentre >= full)
        a = st;
    else
    {
        uint8_t b = (uint8_t)(s->offCentre - dz);
        int count = b == 0 ? 256 : b;
        s->loops = (uint16_t)count;
        a = (uint8_t)(slope * count - s->boost);
        if (a < 0x80 && a >= st)
            a = st;
    }
    return (uint8_t)(a + s->basePower);
}

// A push one way; changing way starts the ramp again from 0
static uint8_t push(WlM2Program *s, uint8_t way)
{
    if (s->way == (way == 1 ? 2 : 1))
        s->powerRamp = 0;
    s->way = way;
    return (uint8_t)(strength(s) + s->basePower + 0x0A);
}

// The effect's target (031A), then the ramp one step towards it and the motor byte (04E7)
static void compute_effect(WlM2Program *s)
{
    int off = 1;
    uint8_t target = 0;
    if (s->calibFailed != 1 && s->enabled)
    {
        off = 0;
        switch (s->effect & 0xF8)
        {
        case 0x20:
            s->way = 0;
            target = (uint8_t)(strength(s) + s->basePower);
            break;
        case 0x30:
        case 0x38:
        {
            int narrow = (s->effect & 0xF8) == 0x30;
            int inZone = narrow ? s->side == 0 : s->offCentre < 8;
            if (inZone || s->side == 0)
                target = zone(s);
            else
            {
                s->way = s->side == 1 ? 2 : 1;
                if (s->oscillating)
                    off = 1;
                else
                    target = narrow ? spring(s, 0x02, 0x15) : spring(s, 0x07, 0x18);
            }
            break;
        }
        case 0x40:
            target = push(s, s->side == 2 ? 2 : 1);
            break;
        case 0x50:
            target = push(s, 1);
            break;
        case 0x60:
            target = push(s, 2);
            break;
        default:
            off = 1;
            break;
        }
    }
    if (off)
    {
        s->way = 0;
        target = 0;
    }
    uint8_t a = s->powerRamp;
    if (a < target)
        s->powerRamp = ++a;
    else if (a > target)
        s->powerRamp = --a;
    if (a >= 0x3F)
    {
        a = 0x3F;
        s->powerRamp = 0x3F;
    }
    uint8_t v = (uint8_t)~a;
    if (s->way == 1)
        v &= 0x7F;
    else if (s->way == 2)
        v &= 0xBF;
    s->port46 = v;
}

// The interrupt (0038 -> 01CD), taken at `start`
static void isr(WlM2Program *s, uint8_t command, uint8_t wheel, int64_t start)
{
    uint8_t old46 = s->port46, old23 = s->port23;
    int running = s->ready != 0;
    s->loops = 0;
    s->ticks++;
    if (!s->testMode)
    {
        s->wheel = wheel;
        if (!s->ready)
            calibrate(s);
        else
        {
            receive_command(s, command);
            s->basePower = (uint8_t)(((distance(s->centre, s->wheel) & 0xF0) >> 4) + s->breakaway + s->boost);
            find_side(s);
            detect_swings(s);
            compute_effect(s);
        }
    }
    s->busyUntil = start + 2395 + 17 * s->loops;
    if (s->port23 != old23)
        queue_write(s, start + 1000, 0x23, s->port23);
    if (s->port46 != old46)
        queue_write(s, running ? s->busyUntil - 254 : start + 1300, 0x46, s->port46);
}

static void prog_interrupt(WlM2Program *s, uint8_t command, uint8_t wheel)
{
    // An interrupt longer than the timer's period holds the next request until its end
    int64_t next = s->time + PERIOD;
    if (s->time >= s->busyUntil)
        isr(s, command, wheel, s->time);
    else
    {
        s->pending = 1;
        if (s->busyUntil < next)
        {
            s->pending = 0;
            isr(s, command, wheel, s->busyUntil);
        }
    }
    int n = 0;
    while (n < s->writes && s->write[n].at < next)
    {
        if (s->write[n].port == 0x46)
            s->shown46 = s->write[n].value;
        else
            s->shown23 = s->write[n].value;
        n++;
    }
    for (int i = n; i < s->writes; i++)
        s->write[i - n] = s->write[i];
    s->writes = (uint8_t)(s->writes - n);
    s->time = next;
}

// ------------------------------------------------------------------------------
// The board in windowsloader
// ------------------------------------------------------------------------------

void wl_m2_board_init(WlM2Board *b)
{
    memset(b, 0, sizeof *b);
}

// The cabinet's panel spring, -1..1 (> 0 pushing left), from the wheel's deflection (-32767..32767,
// > 0 to the right): nothing within 1500, then up to full at 15500
static double panel_spring(double deflection, double full)
{
    double a = deflection < 0 ? -deflection : deflection;
    double f = a <= 1500 ? 0 : a >= 15500 ? full : full * (a - 1500) / 14000;
    return deflection > 0 ? f : -f;
}

// The switches as the Z80 reads them (a switch ON reads 0): normal operation, switch 4 OFF (the
// calibration at power-up), the strength in switches 3-1 (DRIVE_DIP 0..7), as Supermodel's 0xF8
static uint8_t board_switches(int dip)
{
    return (uint8_t)(0xF8 | ((~dip) & 7));
}

void wl_m2_board_play(WlM2Board *b, unsigned char command, double deflection, int mirrored, double ms, int dip, int panel, double *torque,
                      double *spring, double *brake)
{
    dip = dip < 0 ? 0 : dip > 7 ? 7 : dip;
    if (!b->started)
    {
        prog_reset(&b->p, board_switches(dip));
        b->dip = dip;
        b->cycles = 0;
        b->next = 262.0 * PERIOD; // the program's first interrupt (FirstInterruptCycles)
        b->started = 1;
    }
    else if (dip != b->dip)
    {
        // windowsloader: the switches changed in the menu, at once (the board reads them at its start)
        b->p.dip = board_switches(dip);
        if (b->p.ready)
            b->p.dipPower = dip_power(&b->p);
        b->dip = dip;
    }
    if (!b->told && b->p.ready)
    {
        b->told = 1;
        if (b->p.calibFailed)
            wl_log("model 2 drive board: the wheel did not move by power 62 in its calibration: breakaway 5");
        else
            wl_log("model 2 drive board: calibrated, breakaway %d, strength switches %d (+%d)", b->p.breakaway, dip, dip * 4);
    }
    double seen = mirrored ? -deflection : deflection;
    int w = (int)lround(128 + seen * 128 / 32767);
    uint8_t wheel = (uint8_t)(w < 0 ? 0 : w > 255 ? 255 : w);

    // This call's interrupts, the motor byte sampled at each (Supermodel's SampleMotor); at most a
    // second of them after a pause
    if (ms > 1000)
        ms = 1000;
    b->cycles += ms * 4000;
    int samples = 0;
    double sumTorque = 0, sumBrake = 0;
    while (b->next <= b->cycles)
    {
        b->next += PERIOD;
        prog_interrupt(&b->p, command, wheel);
        uint8_t m = b->p.shown46;
        int power = (~m) & 0x3F;
        int down = !(m & 0x80), up = !(m & 0x40);
        if (down != up)
            sumTorque += up ? power : -power; // up: towards the wheel's higher values (the right)
        else
            sumBrake += power; // no way: the clutch holds the wheel to the standing motor
        samples++;
    }
    double meanTorque = samples ? sumTorque / samples : b->lastTorque, meanBrake = samples ? sumBrake / samples : b->lastBrake;
    b->lastTorque = meanTorque;
    b->lastBrake = meanBrake;

    // 63 the full force; > 0 pushing left (down)
    *torque = -meanTorque / 63.0 * (mirrored ? -1 : 1);
    // The brake: against the wheel's speed, full from 4 of the board's 256 steps in a frame of
    // the game (57.5 Hz), as Supermodel's from 4 steps a frame
    double v = ms > 0 ? (deflection - b->lastDeflection) * (1000.0 / 57.5245) / ms : 0;
    v = v < -1024 ? -1024 : v > 1024 ? 1024 : v;
    *brake = meanBrake / 63.0 * v / 1024;
    b->lastDeflection = deflection;
    // The panel spring at full strength (the board's power 63 is 1): PANEL_SPRING percent of Sega
    // Rally's strongest torque (32), as Supermodel's PanelSpring
    *spring = panel_spring(deflection, 32.0 / 63 * panel / 100);
}
