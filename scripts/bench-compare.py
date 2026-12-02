#!/usr/bin/env python3
"""Sets two runs of scripts/bench.sh side by side: python3 scripts/bench-compare.py before.json after.json"""
import json, sys

before, after = (json.load(open(p)) for p in sys.argv[1:3])
print(f"| What | Before (median / p95) | After (median / p95) | Change |")
print("|---|---|---|---|")
for key in sorted(set(before) | set(after)):
    if key == "notes": continue
    b, a = before.get(key), after.get(key)
    cell = lambda r: "—" if r is None else (f"{r['median']:.0f}" if "pages shown" in key else f"{r['median']:.1f} / {r['p95']:.1f} ms")
    change = ""
    if b and a and "pages shown" not in key and a["median"] > 0:
        change = f"{b['median'] / a['median']:.1f}× faster" if b["median"] >= a["median"] else f"{a['median'] / b['median']:.1f}× slower"
    print(f"| {key} | {cell(b)} | {cell(a)} | {change} |")
