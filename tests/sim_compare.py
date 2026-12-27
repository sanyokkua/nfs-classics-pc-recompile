#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""Compares the simulation of two or more runs of The Need for Speed SE, step by step.

  sim_compare.py <last step> <log> <log>...     exit 0 only when every step from 1 to <last step> is in each log once and equal
  sim_compare.py --self-test

A log comes from a run with NFSPC_FPS60_SIMLOG=1 NFSPC_FPS60_SIMLOG_EVERY=1. Compared are each car's position, matrix and speeds
and the player's place. The hash of the player's whole record ("rec") also holds words the drawing writes: differences in it are counted
and shown, not failed."""
import re
import sys

LINE = re.compile(r"\[fps60\] sim step (\d+) cars (\S*) car ((?:[0-9a-f]{8} ){4})rec ([0-9a-f]{8})")


def read(text):
    steps, faults = {}, []
    for m in LINE.finditer(text):
        step = int(m[1])
        if step in steps:
            faults.append(f"step {step} is there twice")
        steps[step] = ((m[2], m[3]), m[4])
    return steps, faults


def compare(last, logs):
    """logs: (name, text) pairs. Gives the faults and the notes."""
    faults, notes, runs = [], [], []
    for name, text in logs:
        steps, own = read(text)
        faults += [f"{name}: {f}" for f in own[:3]]
        missing = [s for s in range(1, last + 1) if s not in steps]
        if missing:
            faults.append(f"{name}: {len(missing)} steps missing, the first is {missing[0]}")
        runs.append((name, steps))
    first_name, first = runs[0]
    for name, steps in runs[1:]:
        both = [s for s in range(1, last + 1) if s in first and s in steps]
        bad = [s for s in both if first[s][0] != steps[s][0]]
        if bad:
            faults.append(f"{name}: {len(bad)} steps differ from {first_name}, the first is {bad[0]}")
        rec = [s for s in both if first[s][1] != steps[s][1]]
        if rec:
            notes.append(f"{name}: the record's hash differs in {len(rec)} steps, the first is {rec[0]}")
    moved = len({state for state, _ in first.values()})
    if moved < last // 2:
        faults.append(f"{first_name}: only {moved} different states in {last} steps: nothing drives")
    return faults, notes


def self_test():
    def log(n, change=None, skip=None, twice=None, rec="0" * 8):
        out = []
        for s in range(1, n + 1):
            if s == skip:
                continue
            state = s + 1000 if s == change else s
            line = f"[fps60] sim step {s} cars {state:08x},{7:08x} car {state:08x} {0:08x} {0:08x} {0:08x} rec {rec}\n"
            out.append(line * (2 if s == twice else 1))
        return "".join(out)
    good = log(50)
    ok = not compare(50, [("a", good), ("b", good + "other text\n")])[0]
    same_but_rec = compare(50, [("a", good), ("b", log(50, rec="1" * 8))])
    ok &= not same_but_rec[0] and len(same_but_rec[1]) == 1
    for name, bad in {"changed": log(50, change=30), "missing": log(50, skip=30), "twice": log(50, twice=30), "short": log(49),
                      "cut": good[:-20], "empty": ""}.items():
        if not compare(50, [("a", good), ("b", bad)])[0]:
            print("not found:", name)
            ok = False
    still = re.sub(r"(cars|car) \S+", r"\1 00000001,00000007", good).replace("car 00000001,00000007", "car 00000001")
    ok &= bool(compare(50, [("a", still), ("b", still)])[0])
    print("self-test", "passed" if ok else "FAILED")
    return 0 if ok else 1


def main(args):
    if args == ["--self-test"]:
        return self_test()
    if len(args) < 3 or not args[0].isdigit():
        print(__doc__)
        return 2
    logs = [(name, open(name, errors="replace").read()) for name in args[1:]]
    faults, notes = compare(int(args[0]), logs)
    for line in notes + faults:
        print(line)
    print("DIFFERENT" if faults else f"equal: {args[0]} steps in {len(logs)} runs")
    return 1 if faults else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
