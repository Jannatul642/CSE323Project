# OSight

**See an operating system think.** OSight simulates the core decisions of an OS in dependency-free C99 (who gets the CPU, which memory page gets evicted, whether a resource request is safe) and runs real POSIX threads to show races, semaphores and deadlock. Every result appears on an interactive browser dashboard.

[![OSight dashboard preview](docs/img/preview.gif)](docs/demo.mp4)

**[Watch the demo video](docs/demo.mp4)** · [Landing page](docs/index.html) · built for CSE323, Operating Systems Design

**Author:** Jannatul Ferdous Mim, ID 1912919042

## What is inside

| Area | Algorithms | What you get |
|---|---|---|
| CPU scheduling | FCFS, SJF, SRTF, Priority (preemptive), Round Robin, Multilevel Feedback Queue | Gantt chart, waiting / turnaround / response time, CPU utilisation, throughput, context switches |
| Page replacement | FIFO, LRU, Optimal, Clock | Frame-by-frame trace with faults and evicted pages; fault rate |
| Belady's anomaly | FIFO vs LRU vs Optimal over 1-7 frames | FIFO goes from 9 faults (3 frames) to **10** (4 frames) |
| Deadlock avoidance | Banker's algorithm | Safe sequence, and a verdict on each request: granted, must wait, or denied as unsafe |
| Synchronization (real threads) | Race condition vs mutex; producer-consumer with semaphores; dining philosophers | Lost updates measured, a bounded buffer whose invariants are checked, and a real deadlock detected with timed locks then avoided by ordering the forks |

Everything is checked in layers (see [Testing](#testing)), and the dashboard only draws what the C engine computed.

## Quick start

Needs `gcc`, `make` and `python3`. No other packages.

```sh
make            # builds ./osight
make test       # unit tests (ASan + UBSan), thread tests (also under ThreadSanitizer), Python cross-check
./osight demo   # a guided tour of every module
```

Open `web/index.html` in a browser for the dashboard (no server needed).

## Command line

```text
osight sched  <fcfs|sjf|srtf|prio|rr|mlfq|all> [-q N] [-f FILE] [--json]
osight page   <fifo|lru|opt|clock|all> [-n FRAMES] [-r "7,0,1,2,..."] [--json]
osight belady [--json]
osight banker [-f FILE] [--req PID r1 r2 ...]... [--json]
osight sync   <race|pc|phil|all> [-t N] [-n N] [-p N] [-c N] [-b N] [-m N] [--json]
osight export > web/data.js
osight demo
```

```sh
./osight sched all -f examples/workload.txt         # compare every scheduler on your own jobs
./osight sched rr -q 2                              # Round Robin with a 2-unit quantum
./osight page opt -n 4 -r "1,2,3,4,1,2,5,1,2,3,4,5" # Optimal, 4 frames
./osight banker --req 1 1 0 2 --req 0 0 2 0         # grant P1, then refuse P0 as unsafe
./osight sync phil                                  # five philosophers: deadlock detected, then avoided
./osight sync pc -p 4 -c 2 -b 3 -n 5000             # 4 producers, 2 consumers, 3-slot buffer
./osight sync race -t 8                             # 8 threads fight over one counter
```

For `sync`, `-n` means increments per thread (race), items per producer (pc) or number of philosophers (phil); `-t` threads, `-p`/`-c` producers/consumers, `-b` buffer slots, `-m` meals.

Workload files list one process per line: `name arrival burst [priority]` (lower priority number means more important; `#` starts a comment). Banker's files are described in [`examples/banker.txt`](examples/banker.txt).

## Scheduling rules, stated precisely

Schedulers disagree on the numbers unless every ambiguous rule is fixed, so these are:

- **Time** is discrete. A process that is not finished keeps its place in line unless the policy says otherwise.
- **Ties** are broken the same way everywhere: keep the running process, then the earlier arrival, then the lower index.
- **Round Robin:** a process arriving exactly when a quantum expires is queued *before* the preempted process.
- **MLFQ:** three levels with quanta `q`, `2q` and FCFS. New jobs start at level 0; using a whole quantum demotes a job; a job is preempted (keeping its level) when a higher level becomes non-empty.
- **Context switches** are dispatches of a process after the first one. Waiting = finish - arrival - burst; response = first run - arrival.

Clock keeps a reference bit per frame and a hand; free frames are filled in hand order.

## Synchronization rules, stated precisely

- **Race demo:** the unlocked loop is a load and a store with a `sched_yield()` between them every 64 iterations, using relaxed atomics. Updates are really lost, even on one core, but the program has no undefined behaviour and ThreadSanitizer stays quiet. The mutex version must equal `threads x increments` exactly.
- **Producer-consumer:** a ring buffer guarded by two counting semaphores (`empty` starts at the capacity, `full` at 0) and one mutex. Each item encodes its producer and sequence number, so the run proves nothing was lost, duplicated or reordered per producer, and that the buffer count never left `[0, capacity]`. Consumers stop on one poison pill each.
- **Dining philosophers:** the naive version makes every philosopher take the left fork and wait at a barrier, so a circular wait is guaranteed. Each then tries the right fork with a 250 ms timed lock; nobody releases anything until all have timed out, so the verdict is deterministic: all stuck. The ordered version takes the lower-numbered fork first, which makes a cycle impossible.

## Layout

```text
src/osight.h      public interface (types, function contracts)
src/sched.c       six CPU schedulers
src/paging.c      four page-replacement algorithms
src/banker.c      safety check and request handling
src/sync.c        race, producer-consumer and dining-philosophers demos on POSIX threads
src/main.c        command-line interface and JSON export
tests/            C unit tests, thread tests and the Python cross-check
web/              dashboard (index.html) and generated data.js
docs/             landing page, demo video, report, screenshots
tools/            record_demo.js, which scripts the demo video
```

## Testing

`make test` runs four independent layers:

1. **Textbook answers.** SJF average wait 7.75 and SRTF 6.5 on the classic four-process example, Round Robin waits of 6, 4 and 7, page faults of 15 / 12 / 9 for FIFO / LRU / Optimal, Belady's 9 then 10, and the Banker's textbook request sequence. Multilevel-feedback and boundary cases were worked out by hand.
2. **Invariants on random input** (over 100,000 engine checks, built with AddressSanitizer and UndefinedBehaviorSanitizer): the Gantt chart has no gaps or overlaps, no process runs before it arrives, every burst is fully served, Optimal is a lower bound on faults, LRU never faults more with more frames, refused Banker requests leave the state untouched.
3. **Threads under two sanitizers.** `tests/test_sync.c` runs the race, producer-consumer (six configurations, including one slot with 8 producers and 8 consumers) and philosopher demos under AddressSanitizer + UBSan and again under ThreadSanitizer, which would report any data race. Tests assert only facts that hold on every run (for example the mutex-protected total is exact, and the naive philosophers always deadlock), never the exact number of lost updates, so they cannot flake.
4. **A second implementation.** `tests/crosscheck.py` is a separately written Python model. It must agree with the C engine on every finish time across 150 random workloads and six schedulers, and on every fault flag across 300 reference strings and four page algorithms.

## Dashboard

`web/index.html` loads `web/data.js`, produced by `./osight export`. After changing the engine, run `make site` (or `make pages` to refresh the copy under `docs/app/` that GitHub Pages serves). Open the live dashboard from the landing page, or locally at `web/index.html`.

## Demo video

`docs/demo.mp4` is produced by `node tools/record_demo.js docs` (Playwright and ffmpeg). Terminal scenes replay the real output of `./osight` and `make test`; dashboard scenes drive the real page.

## Limits

The scheduling and paging parts simulate: time is in abstract units, there is no I/O burst modelling, and the dashboard shows a fixed sample workload (your own workloads run through the CLI). The synchronization demos use real threads, need Linux (POSIX semaphores and barriers) and a C compiler with `-pthread`, and the race demo's exact loss varies from run to run. At most 64 processes, 16 frames and 512 page references.

## Licence

MIT. See [LICENSE](LICENSE). Copyright (c) 2026 Jannatul Ferdous Mim.
