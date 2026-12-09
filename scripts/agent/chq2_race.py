# windowsloader - runs Windows arcade games with emulated cabinet hardware
# Copyright (C) 2026 Benjamin Maurin - njz3
# License: GNU General Public License version 3 (GPL v3)
#
# This program is free software: you can redistribute it and/or modify it under the terms of
# the GNU General Public License version 3 as published by the Free Software Foundation.
# It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even
# the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the LICENSE
# file for the full text. The author reserves the right to change the license of this code.

"""Chase H.Q. 2 taken into a race by the agent (a coin, Start, the accelerator down, the wheel
swept), its motor's force read about every 2 ms, captures along the way:

    python scripts/agent/chq2_race.py game.exe WRITE_DIR [OUT] [SECONDS]

Writes OUT/ffb.csv (time, wheel, force) and OUT/*.bmp; the log is OUT/windowsloader.log.
"""
import math
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wlagent import WLAgent  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
LAUNCHER = os.path.join(ROOT, "bin", "Release", "windowsloader.exe")
GAME = sys.argv[1]
WRITE = sys.argv[2]
OUT = sys.argv[3] if len(sys.argv) > 3 else os.path.join(ROOT, "logs", "chq2-race")
SECONDS = int(sys.argv[4]) if len(sys.argv) > 4 else 90
os.makedirs(OUT, exist_ok=True)


def tap(game, name, seconds=0.3):
    game.set(name, 1)
    time.sleep(seconds)
    game.release(name)


rows = []
extra = ("--timeout", str(SECONDS + 200), "--write-dir", WRITE)
with WLAgent(LAUNCHER, GAME, log=os.path.join(OUT, "windowsloader.log"), extra_args=extra) as game:
    time.sleep(40)
    game.shot(os.path.join(OUT, "attract.bmp"))
    tap(game, "Coin")
    time.sleep(1)
    tap(game, "Coin")
    time.sleep(1)
    for i in range(8):
        tap(game, "Start")
        time.sleep(2.5)
    game.shot(os.path.join(OUT, "start.bmp"))
    game.set("Accelerator", 1)
    start = time.perf_counter()
    game.ffb()
    shots = 0
    while True:
        t = time.perf_counter() - start
        if t > SECONDS:
            break
        wheel = 0.6 * math.sin(t * 0.8)
        game.set("Steering", wheel)
        for _, f in game.ffb():
            rows.append((t, wheel, f))
        if t > 15 * (shots + 1):
            shots += 1
            game.shot(os.path.join(OUT, "race%02d.bmp" % shots))
        time.sleep(0.002)
    game.release("all")

with open(os.path.join(OUT, "ffb.csv"), "w") as out:
    out.write("t,wheel,force\n")
    for r in rows:
        out.write("%.4f,%.3f,%.4f\n" % r)
print("ffb rows", len(rows))
