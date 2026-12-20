#!/usr/bin/env python3
"""Differential test: compare the C engine with an independent Python model.

The reference implementations below are written separately from the C code
(different data structures, no shared logic). Random workloads are fed to both
and every finish time / page-fault flag must match exactly.
"""
import json, random, subprocess, sys, tempfile, os

BIN = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "osight")

def run(args):
    return json.loads(subprocess.check_output([BIN] + args, text=True))

# ---------------- reference CPU schedulers ----------------
def ref_sched(algo, procs, q):
    n = len(procs)
    rem = [p["burst"] for p in procs]
    fin = [None] * n
    arr = [p["arrival"] for p in procs]
    t = 0
    if algo in ("fcfs", "sjf", "srtf", "prio"):
        cur = None
        while any(f is None for f in fin):
            ready = [i for i in range(n) if arr[i] <= t and rem[i] > 0]
            if not ready:
                t += 1; continue
            key = {"fcfs": lambda i: (arr[i], i),
                   "sjf": lambda i: (procs[i]["burst"], arr[i], i),
                   "srtf": lambda i: (rem[i], 0 if i == cur else 1, arr[i], i),
                   "prio": lambda i: (procs[i]["priority"], 0 if i == cur else 1, arr[i], i)}[algo]
            if algo in ("fcfs", "sjf") and cur is not None and rem[cur] > 0:
                nxt = cur
            else:
                nxt = min(ready, key=key)
            cur = nxt
            rem[cur] -= 1; t += 1
            if rem[cur] == 0:
                fin[cur] = t; cur = None
        return fin
    if algo == "rr":
        from collections import deque
        dq, seen = deque(), set()
        def admit(upto):
            for i in range(n):
                if i not in seen and arr[i] <= upto:
                    seen.add(i); dq.append(i)
        admit(0)
        while any(f is None for f in fin):
            if not dq:
                t = min(arr[i] for i in range(n) if i not in seen); admit(t); continue
            i = dq.popleft()
            run_for = min(q, rem[i]); t += run_for; rem[i] -= run_for
            admit(t)
            if rem[i]: dq.append(i)
            else: fin[i] = t
        return fin
    if algo == "mlfq":
        quanta = [q, 2 * q, None]
        levels = [[], [], []]
        lvl = {}
        cur = None; used = 0
        def admit_at(when):
            for i in range(n):
                if arr[i] == when: lvl[i] = 0; levels[0].append(i)
        admit_at(0)
        while any(f is None for f in fin):
            if cur is not None and any(levels[l] for l in range(lvl[cur])):
                levels[lvl[cur]].append(cur); cur = None
            if cur is None:
                for l in range(3):
                    if levels[l]:
                        cur = levels[l].pop(0); used = 0; break
            if cur is None:
                t += 1; admit_at(t); continue
            rem[cur] -= 1; used += 1; t += 1
            admit_at(t)
            if rem[cur] == 0:
                fin[cur] = t; cur = None
            elif quanta[lvl[cur]] is not None and used >= quanta[lvl[cur]]:
                lvl[cur] += 1; levels[lvl[cur]].append(cur); cur = None
        return fin

# ---------------- reference page replacement ----------------
def ref_page(algo, refs, nf):
    frames, faults = [], []
    last, loaded_at, refbit, hand = {}, {}, {}, 0
    slots = [None] * nf
    for t, pg in enumerate(refs):
        if algo == "clock":
            if pg in slots:
                refbit[slots.index(pg)] = 1; faults.append(0); continue
            while refbit.get(hand, 0):
                refbit[hand] = 0; hand = (hand + 1) % nf
            slots[hand] = pg; refbit[hand] = 1; hand = (hand + 1) % nf
            faults.append(1); continue
        if pg in frames:
            last[pg] = t; faults.append(0); continue
        faults.append(1)
        if len(frames) == nf:
            if algo == "fifo":
                victim = min(frames, key=lambda x: loaded_at[x])
            elif algo == "lru":
                victim = min(frames, key=lambda x: last[x])
            else:
                def nxt(x):
                    for k in range(t + 1, len(refs)):
                        if refs[k] == x: return k
                    return len(refs) + 1
                victim = max(frames, key=nxt)
            frames.remove(victim)
        frames.append(pg); loaded_at[pg] = t; last[pg] = t
    return faults

def main():
    rnd = random.Random(2026)
    bad = 0
    for round_ in range(150):
        n = rnd.randint(1, 8)
        procs = [{"name": f"P{i}", "arrival": rnd.randint(0, 15), "burst": rnd.randint(1, 10),
                  "priority": rnd.randint(0, 4)} for i in range(n)]
        q = rnd.randint(1, 5)
        with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as f:
            for p in procs: f.write(f'{p["name"]} {p["arrival"]} {p["burst"]} {p["priority"]}\n')
        try:
            results = run(["sched", "all", "-q", str(q), "-f", f.name, "--json"])
        finally:
            os.unlink(f.name)
        for r in results:
            qq = r["quantum"] if r["algo"] in ("rr", "mlfq") else 0
            expect = ref_sched(r["algo"], procs, qq)
            got = [p["finish"] for p in r["procs"]]
            if expect != got:
                bad += 1; print("SCHED MISMATCH", r["algo"], procs, "q", qq, expect, got)
    for round_ in range(300):
        refs = [rnd.randint(0, rnd.choice([3, 6, 9])) for _ in range(rnd.randint(1, 40))]
        nf = rnd.randint(1, 6)
        results = run(["page", "all", "-n", str(nf), "-r", ",".join(map(str, refs)), "--json"])
        for r in results:
            expect = ref_page(r["algo"], refs, nf)
            got = [1 if s["fault"] else 0 for s in r["steps"]]
            if expect != got:
                bad += 1; print("PAGE MISMATCH", r["algo"], nf, refs)
    print("crosscheck: 150 scheduling workloads x 6 algorithms, 300 page strings x 4 algorithms ->",
          "ALL MATCH" if bad == 0 else f"{bad} MISMATCHES")
    sys.exit(1 if bad else 0)

main()
