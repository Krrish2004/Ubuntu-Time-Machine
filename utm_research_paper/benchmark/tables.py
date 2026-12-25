#!/usr/bin/env python3
"""Turns results.json into results.tex, the numbers and plots of the paper."""
import json, os, statistics

here = os.path.dirname(os.path.abspath(__file__))
data = json.load(open(f"{here}/results.json"))
TOOLS = ["utm", "utm-noverify", "utm-enc", "rsync", "restic"]
WORD = {"utm": "Utm", "utm-noverify": "UtmNoverify", "utm-enc": "UtmEnc", "rsync": "Rsync", "restic": "Restic"}
out = ["% Written by benchmark/tables.py. Do not edit."]


def values(workload, tool, key):
    return [r[key] for r in data["runs"] if r["workload"] == workload and r["tool"] == tool]


def seconds(x):
    return f"{x:.1f}"


def megabytes(x):
    return f"{x / 1e6:.0f}" if x >= 1e6 else f"{x / 1e6:.1f}"


for w in ("tree", "large"):
    for t in TOOLS:
        for k in ("first", "unchanged", "changed", "restore", "first_space", "unchanged_space", "changed_space"):
            m = statistics.median(values(w, t, k))
            name = "r" + w.title() + WORD[t] + "".join(p.title() for p in k.split("_"))
            out.append(f"\\newcommand{{\\{name}}}{{{(megabytes if 'space' in k else seconds)(m)}}}")
    for k in ("first", "unchanged", "changed", "restore"):
        points = []
        for i, t in enumerate(TOOLS):
            v = values(w, t, k)
            m = statistics.median(v)
            points.append(f"({m:.2f},{len(TOOLS) - 1 - i}) +- ({max(v) - m:.2f},0) -= ({m - min(v):.2f},0)")
        out.append(f"\\newcommand{{\\plot{w.title()}{k.title()}}}{{{' '.join(points)}}}")
for w, d in data["workloads"].items():
    out.append(f"\\newcommand{{\\n{w.title()}Files}}{{{d['files']:,}}}".replace(",", "{,}"))
    out.append(f"\\newcommand{{\\n{w.title()}Size}}{{{d['bytes'] / 1e6:.0f}}}")
k = data["kill"]
for name, key in (("Trials", "trials"), ("Full", "killed_full"), ("Linked", "killed_linked"), ("Early", "finished_early"), ("Damaged", "listed_damaged")):
    out.append(f"\\newcommand{{\\kill{name}}}{{{k[key]}}}")
open(f"{here}/results.tex", "w").write("\n".join(out) + "\n")
