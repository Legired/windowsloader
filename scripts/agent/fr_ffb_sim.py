# windowsloader - runs Windows arcade games with emulated cabinet hardware
# Copyright (C) 2026 Benjamin Maurin - njz3
# License: GNU General Public License version 3 (GPL v3)
#
# This program is free software: you can redistribute it and/or modify it under the terms of
# the GNU General Public License version 3 as published by the Free Software Foundation.
# It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even
# the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the LICENSE
# file for the full text. The author reserves the right to change the license of this code.
#
# Code taken from MAME, linuxloader, sm2-emu, Flycast or segatools stays under the license of
# its own project; such code is marked with its origin.

"""Ford Racing Full Blown's force feedback on a simulated cabinet wheel: the game taken into a race
as fr_race.py does, its force (windowsloader's FFB_STRENGTH 100, no damper: the raw force) read
about every 2 ms by the agent, then:

  held-*    the wheel held at a position, the accelerator down: the force the game answers
  free-*    the wheel let go at 0.3 to the left, driven by the force through a model of a cabinet's
            wheel (BackForceFeeder's identification: the level round(|F|^1.2 x 63), 4 ms late, a
            motor saturating at 44 levels, 3559 points/s2 a level, its viscous friction, a little
            centring of its own, the potentiometer's backlash, 5 ms frames each way), for several
            force scales (FFB_STRENGTH) and wheel dampers (FFB_DAMPER, BackForceFeeder's
            coefficient x 0.1 x the speed in half-travels/s, nothing under 0.2)

    python scripts/agent/fr_ffb_sim.py [fordracing.exe] [out folder] [strength/damper ...]

(strength/damper[/accelerator] in percent, e.g. 50/25 or 50/25/60 (accelerator 100 by default); several free
phases in that order)

Prints each phase's force and the free wheel's swing (its range and its spread over the phase's
last 5 s).
"""
import math
import os
import statistics
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wlagent import WLAgent  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
LAUNCHER = os.path.join(ROOT, "bin", "Release", "windowsloader.exe")
GAME = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "games", "fordracing", "FordRacing", "fordracing.exe")
OUT = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "logs", "fr-ffb-sim")
os.makedirs(OUT, exist_ok=True)

HALF = 1583.0  # points of a half-travel (Racecab1)


def tap(game, name, seconds=0.4, value=1):
    game.set(name, value)
    time.sleep(seconds)
    game.release(name)


class Wheel:
    """The cabinet's wheel, its position x in half-travels (> 0 to the left)."""

    def __init__(self, x):
        self.x, self.v, self.m, self.read = x, 0.0, 0.0, x

    def step(self, force, dt):
        level = round(abs(force) ** 1.2 * 63) * (1 if force > 0 else -1) if force else 0
        self.m += (level - self.m) * min(1.0, dt / 0.002) # the motor's first order, 2 ms
        m_eff = 44 * math.tanh(self.m / 44)
        if level:
            c, d = 7.7, 0.0
        else:
            c, d = 4.5, 275.0 / HALF
        a = 3559 * m_eff / HALF - c * self.v - 3.5 * self.x
        if d and abs(self.v) > 1e-4:
            a -= d * math.copysign(1, self.v)
        self.v += a * dt
        self.x += self.v * dt
        if abs(self.x) > 1:
            self.x, self.v = math.copysign(1, self.x), 0.0
        # the potentiometer behind 15 points of backlash
        gap = 15 / HALF / 2
        if self.x - self.read > gap:
            self.read = self.x - gap
        elif self.read - self.x > gap:
            self.read = self.x + gap


rows = []


def run(game, phase, seconds, steering=None, scale=1.0, damper=0.0, throttle=1.0):
    game.set("Accelerator", throttle)
    wheel = Wheel(0.3 if steering is None else steering)
    out = []   # (time the force reaches the motor, force)
    seen = []  # (time the game reads it, position)
    force, applied, start = 0.0, 0.0, time.perf_counter()
    last = start
    game.ffb()
    while True:
        now = time.perf_counter()
        t = now - start
        if t > seconds:
            break
        for _, f in game.ffb():
            force = f
        if steering is not None:
            game.set("Steering", steering)
            rows.append((t, phase, steering, force))
            time.sleep(0.002)
            continue
        out.append((now + 0.004 + 0.005 + 0.005, force * scale)) # 4 ms pure, a frame, the BackForceFeeder loop
        # the simulated wheel, in steps of 0.5 ms up to now
        dt = now - last
        last = now
        n = max(1, int(dt / 0.0005))
        for _ in range(n):
            while out and out[0][0] <= now:
                applied = out.pop(0)[1]
            speed = wheel.v
            damp = -damper * 0.1 * speed if abs(speed) > 0.2 else 0.0
            wheel.step(max(-1.0, min(1.0, applied + damp)), dt / n)
        seen.append((now + 0.005, wheel.read))
        while seen and seen[0][0] <= now:
            game.set("Steering", max(-1.0, min(1.0, seen.pop(0)[1])))
        rows.append((t, phase, wheel.x, force))
        time.sleep(0.002)
    game.release("Steering")


def summary(phase):
    r = [x for x in rows if x[1] == phase]
    if not r:
        return
    f = [x[3] for x in r]
    tail = [x[2] for x in r if x[0] > r[-1][0] - 5]
    print("%-18s force mean %+.3f largest %.3f; wheel %+.2f..%+.2f, last 5 s spread %.3f" %
          (phase, statistics.mean(f), max(abs(v) for v in f), min(x[2] for x in r), max(x[2] for x in r), statistics.pstdev(tail)),
          flush=True)


extra = ("--timeout", "600", "--set", "Game.fordracing.FFB_STRENGTH=100", "--set", "Game.fordracing.FFB_DAMPER=0")
with WLAgent(LAUNCHER, GAME, log=os.path.join(OUT, "windowsloader.log"), extra_args=extra) as game:
    time.sleep(12)
    tap(game, "Start", 0.3)
    time.sleep(2)
    tap(game, "Accelerator")  # vehicle class
    time.sleep(2)
    tap(game, "Accelerator")  # vehicle
    time.sleep(2)
    tap(game, "Accelerator")  # automatic
    time.sleep(2)
    tap(game, "Accelerator")  # track
    time.sleep(2)
    tap(game, "Accelerator")
    time.sleep(12)  # loading, countdown
    game.shot(os.path.join(OUT, "race.bmp"))
    phases = []
    for s in (0.0, 0.1, -0.1, 0.3, -0.3):
        name = "held%+.1f" % s
        run(game, name, 3, steering=s)
        phases.append(name)
    for k, t in enumerate((1.0, 0.5, 1.0, 0.5, 1.0, 0.5)):
        name = "held0-%d-throttle%d" % (k, t * 100)
        run(game, name, 4, steering=0.0, throttle=t)
        phases.append(name)
    sets = [[float(v) / 100 for v in (a + "/100").split("/")[:3]] for a in sys.argv[3:]] or         [(1.0, 0.0, 1.0), (0.7, 0.0, 1.0), (0.7, 0.25, 1.0), (0.7, 0.5, 1.0), (0.7, 1.0, 1.0), (0.5, 0.25, 1.0), (0.5, 0.0, 1.0)]
    for k, (scale, damper, throttle) in enumerate(sets):
        name = "free%d-s%d-d%d-t%d" % (k, scale * 100, damper * 100, throttle * 100)
        run(game, name, 9, scale=scale, damper=damper, throttle=throttle)
        phases.append(name)
    game.shot(os.path.join(OUT, "end.bmp"))

with open(os.path.join(OUT, "fr-ffb-sim.csv"), "w") as out:
    out.write("t,phase,wheel,force\n")
    for r in rows:
        out.write("%.4f,%s,%.4f,%.4f\n" % r)
for p in phases:
    summary(p)
