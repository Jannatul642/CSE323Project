/*
 * OSight unit tests.
 *
 * Expected values come from textbook examples (Silberschatz, Operating System
 * Concepts) or were worked out by hand, then the engine is stressed with
 * randomised workloads whose results must satisfy scheduling invariants.
 */
#include "osight.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static int checks = 0, failures = 0;

#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_NEAR(a, b) CHECK(fabs((a) - (b)) < 1e-6)

static Proc mk(const char *name, int arrival, int burst, int pri)
{
    Proc p;
    memset(&p, 0, sizeof p);
    strncpy(p.name, name, sizeof p.name - 1);
    p.arrival = arrival; p.burst = burst; p.priority = pri;
    return p;
}

static SchedResult R;   /* large, keep off the stack */
static PageResult  G;

/* ---------------- scheduling: textbook examples ---------------- */

static void test_textbook_schedulers(void)
{
    /* Silberschatz example: P1 0/8, P2 1/4, P3 2/9, P4 3/5 */
    Proc p[4] = { mk("P1", 0, 8, 2), mk("P2", 1, 4, 4), mk("P3", 2, 9, 1), mk("P4", 3, 5, 3) };

    CHECK(sched_run("fcfs", p, 4, 0, &R) == SCHED_OK);
    CHECK_NEAR(R.avg_wait, 8.75);
    CHECK(R.makespan == 26);

    CHECK(sched_run("sjf", p, 4, 0, &R) == SCHED_OK);
    CHECK_NEAR(R.avg_wait, 7.75);
    CHECK(R.st[2].finish == 26 && R.st[3].finish == 17);   /* P4 jumps ahead of P3 */

    CHECK(sched_run("srtf", p, 4, 0, &R) == SCHED_OK);
    CHECK_NEAR(R.avg_wait, 6.5);
    CHECK_NEAR(R.avg_turn, 13.0);
    CHECK(R.st[0].waiting == 9 && R.st[1].waiting == 0 && R.st[2].waiting == 15 && R.st[3].waiting == 2);

    /* Preemptive priority, hand-worked: P1 0-2, P3 2-11, P1 11-17, P4 17-22, P2 22-26 */
    CHECK(sched_run("prio", p, 4, 0, &R) == SCHED_OK);
    CHECK(R.nseg == 5);
    CHECK(R.seg[0].pid == 0 && R.seg[0].end == 2);
    CHECK(R.seg[1].pid == 2 && R.seg[1].end == 11);
    CHECK(R.st[1].finish == 26 && R.st[3].finish == 22);
    CHECK_NEAR(R.avg_wait, 11.0);
}

static void test_round_robin(void)
{
    /* Silberschatz example: bursts 24, 3, 3 at time 0, quantum 4 -> waits 6, 4, 7 */
    Proc a[3] = { mk("P1", 0, 24, 0), mk("P2", 0, 3, 0), mk("P3", 0, 3, 0) };
    Proc b[2] = { mk("A", 0, 6, 0), mk("B", 4, 2, 0) };

    CHECK(sched_run("rr", a, 3, 4, &R) == SCHED_OK);
    CHECK(R.st[0].waiting == 6 && R.st[1].waiting == 4 && R.st[2].waiting == 7);
    CHECK_NEAR(R.avg_wait, 17.0 / 3.0);
    CHECK(R.quantum == 4);

    /* A process arriving exactly when a quantum expires is queued before the preempted one. */
    CHECK(sched_run("rr", b, 2, 4, &R) == SCHED_OK);
    CHECK(R.nseg == 3);
    CHECK(R.seg[0].pid == 0 && R.seg[0].end == 4);
    CHECK(R.seg[1].pid == 1 && R.seg[1].start == 4 && R.seg[1].end == 6);
    CHECK(R.seg[2].pid == 0 && R.seg[2].end == 8);

    /* Quantum larger than every burst degenerates to FCFS. */
    CHECK(sched_run("rr", a, 3, 100, &R) == SCHED_OK);
    CHECK(R.st[0].finish == 24 && R.st[1].finish == 27 && R.st[2].finish == 30);
}

static void test_mlfq(void)
{
    /* Hand-worked, base quantum 2 (levels: 2, 4, FCFS):
     * P1 0-2 (demoted), P2 2-4 (demoted), P1 4-7 done, P2 7-8 done. */
    Proc p[2] = { mk("P1", 0, 5, 0), mk("P2", 1, 3, 0) };
    CHECK(sched_run("mlfq", p, 2, 2, &R) == SCHED_OK);
    CHECK(R.nseg == 4);
    CHECK(R.seg[0].pid == 0 && R.seg[0].start == 0 && R.seg[0].end == 2);
    CHECK(R.seg[1].pid == 1 && R.seg[1].end == 4);
    CHECK(R.seg[2].pid == 0 && R.seg[2].end == 7);
    CHECK(R.seg[3].pid == 1 && R.seg[3].end == 8);
    CHECK(R.st[0].waiting == 2 && R.st[1].waiting == 4);
    CHECK(R.st[0].response == 0 && R.st[1].response == 1);

    /* A short job arriving while a long one sits in a lower level must preempt it. */
    {
        Proc q[2] = { mk("LONG", 0, 20, 0), mk("SHORT", 6, 1, 0) };
        CHECK(sched_run("mlfq", q, 2, 2, &R) == SCHED_OK);
        CHECK(R.st[1].response <= 1);        /* gets the CPU at once, not after LONG */
        CHECK(R.st[1].finish < R.st[0].finish);
    }
}

static void test_idle_and_metrics(void)
{
    Proc p[2] = { mk("A", 0, 2, 0), mk("B", 5, 2, 0) };
    const char *const algos[] = {"fcfs", "sjf", "srtf", "prio", "rr", "mlfq"};
    int i;
    for (i = 0; i < 6; i++) {
        CHECK(sched_run(algos[i], p, 2, 0, &R) == SCHED_OK);
        CHECK(R.makespan == 7);
        CHECK(R.nseg == 3 && R.seg[1].pid == -1 && R.seg[1].start == 2 && R.seg[1].end == 5);
        CHECK_NEAR(R.cpu_util, 100.0 * 4 / 7);
        CHECK_NEAR(R.throughput, 2.0 / 7);
        CHECK(R.switches == 1);
        CHECK(R.avg_wait == 0.0);
    }
}

static unsigned rng_state = 12345u;
static int rnd(int lo, int hi)
{
    rng_state = rng_state * 1103515245u + 12345u;
    return lo + (int)((rng_state >> 16) % (unsigned)(hi - lo + 1));
}

static void test_random_invariants(void)
{
    const char *const algos[] = {"fcfs", "sjf", "srtf", "prio", "rr", "mlfq"};
    int round, a, i;
    for (round = 0; round < 300; round++) {
        Proc p[12];
        int n = rnd(1, 12);
        for (i = 0; i < n; i++) {
            char name[16];
            sprintf(name, "T%d", i);
            p[i] = mk(name, rnd(0, 25), rnd(1, 15), rnd(0, 5));
        }
        for (a = 0; a < 6; a++) {
            int ran[MAX_PROC] = {0}, s, prev_end = 0, busy = 0;
            int q = rnd(1, 6);
            CHECK(sched_run(algos[a], p, n, q, &R) == SCHED_OK);
            for (s = 0; s < R.nseg; s++) {
                const Seg *g = &R.seg[s];
                CHECK(g->start == prev_end);                 /* gap-free, no overlap */
                CHECK(g->end > g->start);
                if (g->pid >= 0) {
                    ran[g->pid] += g->end - g->start;
                    CHECK(g->start >= p[g->pid].arrival);    /* never runs before arriving */
                    busy += g->end - g->start;
                }
                prev_end = g->end;
            }
            CHECK(prev_end == R.makespan);
            for (i = 0; i < n; i++) {
                CHECK(ran[i] == p[i].burst);                 /* every burst fully served */
                CHECK(R.st[i].waiting >= 0 && R.st[i].response >= 0);
                CHECK(R.st[i].turnaround == R.st[i].waiting + p[i].burst);
                CHECK(R.st[i].response <= R.st[i].waiting);
            }
            CHECK(R.cpu_util <= 100.0 + 1e-9);
            (void)busy;
        }
    }
}

static void test_sched_errors(void)
{
    Proc ok[1] = { mk("A", 0, 3, 0) }, bad[1] = { mk("A", 0, 0, 0) }, neg[1] = { mk("A", -1, 3, 0) };
    CHECK(sched_run("nope", ok, 1, 0, &R) == SCHED_BAD_ALGO);
    CHECK(sched_run("fcfs", ok, 0, 0, &R) == SCHED_BAD_INPUT);
    CHECK(sched_run("fcfs", ok, MAX_PROC + 1, 0, &R) == SCHED_BAD_INPUT);
    CHECK(sched_run("fcfs", bad, 1, 0, &R) == SCHED_BAD_INPUT);
    CHECK(sched_run("fcfs", neg, 1, 0, &R) == SCHED_BAD_INPUT);
    CHECK(sched_run("rr", ok, 1, -5, &R) == SCHED_OK && R.quantum == 4);   /* falls back to default */
}

/* ---------------- paging ---------------- */

static void test_paging(void)
{
    static const int ref[] = {7,0,1,2,0,3,0,4,2,3,0,3,2,1,2,0,1,7,0,1};
    static const int bel[] = {1,2,3,4,1,2,5,1,2,3,4,5};
    int f, prev_lru = 1000;

    CHECK(page_run("fifo", ref, 20, 3, &G) == PAGE_OK && G.faults == 15 && G.hits == 5);
    CHECK(page_run("lru",  ref, 20, 3, &G) == PAGE_OK && G.faults == 12);
    CHECK(page_run("opt",  ref, 20, 3, &G) == PAGE_OK && G.faults == 9);
    CHECK(page_run("clock", ref, 20, 3, &G) == PAGE_OK && G.faults == 14);
    CHECK_NEAR(G.fault_rate, 0.7);

    /* Belady's anomaly: FIFO faults go UP from 3 to 4 frames. */
    page_run("fifo", bel, 12, 3, &G); CHECK(G.faults == 9);
    page_run("fifo", bel, 12, 4, &G); CHECK(G.faults == 10);
    /* LRU and OPT are stack algorithms: more frames never hurts. */
    for (f = 1; f <= 8; f++) {
        page_run("lru", bel, 12, f, &G);
        CHECK(G.faults <= prev_lru);
        prev_lru = G.faults;
    }

    /* Spot-check the trace: the 3rd access under FIFO evicts nothing, the 4th evicts page 7. */
    page_run("fifo", ref, 20, 3, &G);
    CHECK(G.step[2].fault && G.step[2].victim == -1);
    CHECK(G.step[3].fault && G.step[3].victim == 7);
    CHECK(G.step[4].fault == 0 && G.step[4].victim == -1);       /* hit on page 0 */

    /* OPT is a lower bound for every algorithm on every frame count. */
    for (f = 1; f <= 6; f++) {
        int opt, a;
        const char *const others[] = {"fifo", "lru", "clock"};
        page_run("opt", ref, 20, f, &G); opt = G.faults;
        for (a = 0; a < 3; a++) {
            page_run(others[a], ref, 20, f, &G);
            CHECK(G.faults >= opt);
        }
    }

    CHECK(page_run("zzz", ref, 20, 3, &G) == PAGE_BAD_ALGO);
    CHECK(page_run("fifo", ref, 0, 3, &G) == PAGE_BAD_INPUT);
    CHECK(page_run("fifo", ref, 20, 0, &G) == PAGE_BAD_INPUT);
    CHECK(page_run("fifo", ref, 20, MAX_FRAMES + 1, &G) == PAGE_BAD_INPUT);
    { int neg[2] = {1, -4}; CHECK(page_run("fifo", neg, 2, 2, &G) == PAGE_BAD_INPUT); }
}

/* ---------------- Banker's algorithm ---------------- */

static void textbook_bank(BankState *s)
{
    static const int alloc[5][3] = {{0,1,0},{2,0,0},{3,0,2},{2,1,1},{0,0,2}};
    static const int max[5][3]   = {{7,5,3},{3,2,2},{9,0,2},{2,2,2},{4,3,3}};
    int i, j;
    memset(s, 0, sizeof *s);
    s->n = 5; s->m = 3;
    for (i = 0; i < 5; i++) for (j = 0; j < 3; j++) { s->alloc[i][j] = alloc[i][j]; s->max[i][j] = max[i][j]; }
    s->avail[0] = 3; s->avail[1] = 3; s->avail[2] = 2;
}

static void test_banker(void)
{
    BankState s, before;
    int seq[MAX_BANK_P], i, ok;
    static const int p1[3] = {1, 0, 2}, p4[3] = {3, 3, 0}, p0[3] = {0, 2, 0};
    static const int big[3] = {9, 0, 0}, neg[3] = {-1, 0, 0};

    textbook_bank(&s);
    CHECK(bank_safe(&s, seq) == 1);
    {   /* whatever order is found must really be executable */
        int work[3] = {3, 3, 2}, j;
        for (i = 0; i < 5; i++) {
            for (j = 0; j < 3; j++) CHECK(s.max[seq[i]][j] - s.alloc[seq[i]][j] <= work[j]);
            for (j = 0; j < 3; j++) work[j] += s.alloc[seq[i]][j];
        }
    }
    CHECK(seq[0] == 1 && seq[1] == 3);

    CHECK(bank_request(&s, 1, p1) == BANK_GRANTED);                 /* textbook: granted */
    CHECK(s.avail[0] == 2 && s.avail[1] == 3 && s.avail[2] == 0 && s.alloc[1][0] == 3);

    before = s;
    CHECK(bank_request(&s, 4, p4) == BANK_MUST_WAIT);               /* not enough free */
    CHECK(bank_request(&s, 0, p0) == BANK_UNSAFE);                  /* free, but unsafe */
    CHECK(bank_request(&s, 1, big) == BANK_EXCEEDS_NEED);
    CHECK(bank_request(&s, 1, neg) == BANK_BAD_INPUT);
    CHECK(bank_request(&s, 9, p0) == BANK_BAD_INPUT);
    ok = memcmp(&s, &before, sizeof s) == 0;
    CHECK(ok);                                                      /* refusals leave state untouched */

    /* A genuinely unsafe state: two processes each holding one unit and needing two. */
    memset(&s, 0, sizeof s);
    s.n = 2; s.m = 1;
    s.alloc[0][0] = 1; s.alloc[1][0] = 1; s.max[0][0] = 2; s.max[1][0] = 2; s.avail[0] = 0;
    CHECK(bank_safe(&s, seq) == 0);
}

int main(void)
{
    test_textbook_schedulers();
    test_round_robin();
    test_mlfq();
    test_idle_and_metrics();
    test_random_invariants();
    test_sched_errors();
    test_paging();
    test_banker();
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
