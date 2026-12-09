# windowsloader - runs Windows arcade games with emulated cabinet hardware
# Copyright (C) 2026 Benjamin Maurin - njz3
# License: GNU General Public License version 3 (GPL v3)
#
# This program is free software: you can redistribute it and/or modify it under the terms of
# the GNU General Public License version 3 as published by the Free Software Foundation.
# It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even
# the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the LICENSE
# file for the full text. The author reserves the right to change the license of this code.

"""Chase H.Q. 2's force feedback on a simulated cabinet wheel (fr_ffb_sim.py's model of a
cabinet's wheel): the game taken into a race, its raw torque read (FFB_STRENGTH 100, FFB_AVERAGE 0,
no damper), then the wheel let go for each setting strength/average/damper (percent, ms, percent),
the scale, the mean and the damper applied here as windowsloader and the wheel would:

    python scripts/agent/chq2_ffb_sim.py game.exe WRITE_DIR OUT 50/70/50 70/0/0 ...

Prints each phase's force and the free wheel's swing.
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
GAME, WRITE, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
SETS = [[float(v) for v in a.split("/")] for a in sys.argv[4:]] or [[70, 0, 0], [50, 70, 50]]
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




def tap(game, name, seconds=0.3):
    game.set(name, 1)
    time.sleep(seconds)
    game.release(name)


rows = []


def run(game, phase, seconds, scale, average, damper):
    game.set("Accelerator", 1)
    wheel = Wheel(0.3)
    out, seen, held = [], [], []  # held: (time, raw force) at each change
    raw, applied, start = 0.0, 0.0, time.perf_counter()
    last = start
    game.ffb()
    while True:
        now = time.perf_counter()
        t = now - start
        if t > seconds:
            break
        for _, f in game.ffb():
            raw = f
            held.append((now, f))
        held = [h for h in held if h[0] > now - 0.5] or [(now, raw)]
        if average > 0:
            frm, s = now - average / 1000.0, 0.0
            for i, (at, f) in enumerate(held):
                end = held[i + 1][0] if i + 1 < len(held) else now
                a = max(at, frm)
                if end > a:
                    s += (end - a) * f
            span = now - max(held[0][0], frm)
            force = s / span if span > 0 else raw
        else:
            force = raw
        out.append((now + 0.014, force * scale))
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
        rows.append((t, phase, wheel.x, force * scale))
        time.sleep(0.002)
    game.release("Steering")


extra = ("--timeout", "900", "--write-dir", WRITE, "--set", "Game.chasehq2.FFB_STRENGTH=100", "--set", "Game.chasehq2.FFB_AVERAGE=0",
         "--set", "Game.chasehq2.FFB_DAMPER=0")
phases = []
with WLAgent(LAUNCHER, GAME, log=os.path.join(OUT, "windowsloader.log"), extra_args=extra) as game:
    time.sleep(40)
    tap(game, "Coin")
    time.sleep(1)
    for i in range(8):
        tap(game, "Start")
        time.sleep(2.5)
    game.set("Accelerator", 1)
    time.sleep(3)
    for k, (s, a, d) in enumerate(SETS):
        name = "free%d-s%d-a%d-d%d" % (k, s, a, d)
        run(game, name, 10, s / 100.0, a, d / 100.0)
        phases.append(name)
    game.shot(os.path.join(OUT, "end.bmp"))

with open(os.path.join(OUT, "ffb-sim.csv"), "w") as f:
    f.write("t,phase,wheel,force\n")
    for r in rows:
        f.write("%.4f,%s,%.4f,%.4f\n" % r)
for p in phases:
    r = [x for x in rows if x[1] == p and x[0] > 2]
    if not r:
        continue
    v = [abs(b[2] - a[2]) / (b[0] - a[0]) for a, b in zip(r, r[1:]) if b[0] > a[0]]
    print("%-22s force |mean| %.3f largest %.3f; wheel %+.2f..%+.2f, sd %.3f, speed %.2f, at a stop %.0f%%" % (
        p, statistics.mean(abs(x[3]) for x in r), max(abs(x[3]) for x in r), min(x[2] for x in r), max(x[2] for x in r),
        statistics.pstdev([x[2] for x in r]), statistics.mean(v), 100.0 * sum(1 for x in r if abs(x[2]) > 0.97) / len(r)), flush=True)
