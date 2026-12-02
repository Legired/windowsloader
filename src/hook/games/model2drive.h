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

// Daytona USA's Model 2 drive board (its program EPR-16488A, as sm2-emu reads it: written again
// for windowsloader from sm2-emu's description, github.com/dmanlfc/sm2-emu, Daniel Martin (dmanlfc)
// and the sm2-emu contributors, GPL v3), played from the game's commands and the wheel's position,
// with the cabinet's panel spring. The games made again from Model 2 programs that still send its
// commands: Daytona Championship USA (daytona.cpp), Sega Racing Classic (ringedge.cpp).
//   0x        the forces on (0x0A, or a low nibble of 5 or more) or off
//   1x        nothing; 20-27 hold: a brake against the wheel's movement; 28-2F nothing
//   30-37     centring: dead within 2 steps of the board's 128 a side, full at 0x15
//   38-3F     the same, dead within 7, full at 0x18
//   40-47     uncentring: away from the centre; 50-57 to the left; 60-67 to the right
//   7x        a boost of 2 to 9; 8x to Fx the board's own requests (no force)
// The board's power follows its target by 1 a millisecond, at most 63, as a constant force (or a
// brake when it has no side); the panel's spring is added.

struct WlM2Board
{
    int on, effect, boost;
    int side, power, target;  // the output: a side, a power 0..255 (63 at most out)
    double tick;              // milliseconds, the board's interrupts
    double leftCentre;        // when the wheel last left the centre
    double sinceCentre, away; // how long it has been at the centre, away from it
    int atCentre, swings, swinging;
    double lastDeflection;
};

// A board on from the start (a game whose command is read once a frame would miss a 0x0A
// followed by an effect in the same frame)
void wl_m2_board_init(WlM2Board *b);

// One step, ms milliseconds after the last: the command, the wheel (deflection -32767..32767, > 0
// to the right), the race mirrored (the wheel the game reads turned over), the board's switches
// (DRIVE_DIP 0..7: each adds 4 to every power) and the panel's spring (PANEL_SPRING, percent of Sega
// Rally's strongest torque). The forces to play, -1..1, > 0 pushing left (wl_ffb_set_parts')
void wl_m2_board_play(WlM2Board *b, unsigned char command, double deflection, int mirrored, double ms, int dip, int panel, double *torque,
                      double *spring, double *brake);
