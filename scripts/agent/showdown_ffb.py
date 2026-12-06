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

"""DiRT Showdown's force feedback without a wheel: the game taken into a race as grid_race.py
does, then the force it sends (> 0 to the left) recorded about every 10 ms in phases:

  stopped     the wheel held at the centre, no pedal
  held-left   the wheel held a little to the left (0.15), stopped
  held-right  the same to the right
  slow        the accelerator at 0.35, the wheel held at the centre
  free        the accelerator at 0.35, the wheel simulated: a mass the force moves, its friction
              (the game's force read back as its own wheel: does the loop swing?)

    python scripts/agent/showdown_ffb.py [Showdown.exe] [out folder] [unused] [free wheel friction /s] [speed]

Writes <out>/showdown-ffb.csv (t, phase, steering, force) and prints each phase's mean, its
spread and its largest force, and the free wheel's swing.
"""
import os
import random
import statistics
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wlagent import AgentError, WLAgent  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
LAUNCHER = os.path.join(ROOT, "bin", "Release", "windowsloader.exe")
GAME = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "games", "showdown", "Showdown", "Showdown.exe")
OUT = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "logs", "showdown-ffb")
SMOOTH = sys.argv[3] if len(sys.argv) > 3 else "0"
DAMPING = float(sys.argv[4]) if len(sys.argv) > 4 else 1.0
SPEED = "speed" in sys.argv[5:]
MENUS = "menus" in sys.argv[5:] # the free wheel's friction, 1 /s; more stands for a damper on the wheel
os.makedirs(OUT, exist_ok=True)


def tap(game, name, seconds=0.3, value=1):
    game.set(name, value)
    time.sleep(seconds)
    game.release(name)


rows = []


def record(game, phase, seconds, steering=0.0, accelerator=0.0, free=False):
    game.set("Steering", steering)
    if accelerator:
        game.set("Accelerator", accelerator)
    else:
        game.release("Accelerator")
    force, x, v = 0.0, steering, 0.0
    if free:
        x = 0.2 # let go turned a little to the left
    delayed = []
    game.ffb()
    start = last = time.perf_counter()
    while True:
        now = time.perf_counter()
        t, dt = now - start, now - last
        last = now
        if t > seconds:
            break
        for _, f in game.ffb():
            delayed.append((now + 0.03, f)) # the motor 30 ms behind (USB, BackForceFeeder)
        while delayed and delayed[0][0] <= now:
            force = delayed.pop(0)[1]
        if free:
            # a quick wheel: the full force turns it 40 /s2 (x 1 the lock), its friction takes
            # 1 /s of its speed; the force > 0 pushes to the left, the steering > 0 left; read
            # back by its sensor in steps of 1/128 with a little noise
            v += (force * 40.0 - DAMPING * v) * dt
            x = max(-1.0, min(1.0, x + v * dt))
            if abs(x) == 1.0:
                v = 0.0
            read = round((x + random.uniform(-0.004, 0.004)) * 128) / 128
            game.set("Steering", read)
        rows.append((t, phase, x, force))
        time.sleep(0.01)
    game.release("all")


def summary(phase):
    f = [r[3] for r in rows if r[1] == phase]
    s = [r[2] for r in rows if r[1] == phase]
    if not f:
        print("%-11s no force" % phase)
        return
    print("%-11s %4d samples, force mean %+.3f, spread %.3f, largest %.3f; wheel %+.2f..%+.2f" %
          (phase, len(f), statistics.mean(f), statistics.pstdev(f), max(abs(x) for x in f), min(s), max(s)), flush=True)


extra = ("--timeout", "600")
with WLAgent(LAUNCHER, GAME, log=os.path.join(OUT, "windowsloader.log"), extra_args=extra) as game:
    time.sleep(25)
    menus = []
    for k, s in enumerate("SwSwSwSwSwww"):
        if s == "S":
            tap(game, "Start")
        time.sleep(3 if s == "w" else 0.7)
        if MENUS and s == "S":
            # each menu: the wheel held at 0.1 to the left, then let go free
            name = "menu%d" % k
            game.shot(os.path.join(OUT, name + ".bmp"))
            record(game, name + "-held", 3, steering=0.1)
            record(game, name + "-free", 4, free=True)
            menus += [name + "-held", name + "-free"]
    game.shot(os.path.join(OUT, "race.bmp"))
    if MENUS:
        pass
    elif SPEED:
        # the spring against the speed: the wheel held at 0.1 to the left, stopped, then rolling
        # slowly, then after 8 s of full accelerator (the car turning a little)
        record(game, "spring-stop", 4, steering=0.1)
        record(game, "spring-slow", 5, steering=0.1, accelerator=0.35)
        record(game, "launch", 8, accelerator=1.0)
        record(game, "spring-fast", 3, steering=0.1, accelerator=1.0)
        record(game, "spring-fast-r", 3, steering=-0.1, accelerator=1.0)
    else:
        record(game, "stopped", 6)
        record(game, "held-left", 4, steering=0.15)
        record(game, "held-right", 4, steering=-0.15)
        record(game, "slow", 8, accelerator=0.35)
        record(game, "free", 15, accelerator=0.35, free=True)
    game.shot(os.path.join(OUT, "end.bmp"))

with open(os.path.join(OUT, "showdown-ffb.csv"), "w") as out:
    out.write("t,phase,steering,force\n")
    for r in rows:
        out.write("%.3f,%s,%.3f,%.4f\n" % r)
for phase in (menus if MENUS else ("spring-stop", "spring-slow", "launch", "spring-fast", "spring-fast-r") if SPEED else
              ("stopped", "held-left", "held-right", "slow", "free")):
    summary(phase)
