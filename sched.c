/*
 * CPU scheduling simulator.
 *
 * Every algorithm advances a discrete clock. Ties are always broken the same
 * way (keep the running process, then earlier arrival, then lower index) so
 * runs are reproducible and can be checked by hand.
 */
#include "osight.h"
#include <string.h>

const char *const SCHED_ALGOS[] = {"fcfs", "sjf", "srtf", "prio", "rr", "mlfq", 0};

enum { A_FCFS, A_SJF, A_SRTF, A_PRIO, A_RR, A_MLFQ };

const char *sched_title(const char *algo)
{
    if (!strcmp(algo, "fcfs")) return "First-Come First-Served";
    if (!strcmp(algo, "sjf"))  return "Shortest Job First (non-preemptive)";
    if (!strcmp(algo, "srtf")) return "Shortest Remaining Time First";
    if (!strcmp(algo, "prio")) return "Priority (preemptive)";
    if (!strcmp(algo, "rr"))   return "Round Robin";
    if (!strcmp(algo, "mlfq")) return "Multilevel Feedback Queue (3 levels)";
    return algo;
}

int sched_default_quantum(const char *algo)
{
    if (!strcmp(algo, "rr"))   return 4;
    if (!strcmp(algo, "mlfq")) return 2;
    return 0;
}

static int algo_id(const char *a)
{
    if (!strcmp(a, "fcfs")) return A_FCFS;
    if (!strcmp(a, "sjf"))  return A_SJF;
    if (!strcmp(a, "srtf")) return A_SRTF;
    if (!strcmp(a, "prio")) return A_PRIO;
    if (!strcmp(a, "rr"))   return A_RR;
    if (!strcmp(a, "mlfq")) return A_MLFQ;
    return -1;
}

/* Append [t0,t1) to the Gantt chart, merging with the previous segment. */
static int span(SchedResult *r, int pid, int t0, int t1)
{
    if (r->nseg > 0) {
        Seg *s = &r->seg[r->nseg - 1];
        if (s->pid == pid && s->end == t0) { s->end = t1; return 0; }
    }
    if (r->nseg >= MAX_SEG) return -1;
    r->seg[r->nseg].pid = pid;
    r->seg[r->nseg].start = t0;
    r->seg[r->nseg].end = t1;
    r->nseg++;
    return 0;
}

static long key1(int alg, const Proc *p, const int *rem, int i)
{
    switch (alg) {
    case A_FCFS: return p[i].arrival;
    case A_SJF:  return p[i].burst;
    case A_SRTF: return rem[i];
    case A_PRIO: return p[i].priority;
    default:     return 0;
    }
}

/* Choose the next process among those that have arrived and still need CPU. */
static int pick(int alg, const Proc *p, int n, const int *rem, int t, int cur)
{
    int best = -1, i;
    for (i = 0; i < n; i++) {
        if (p[i].arrival > t || rem[i] <= 0) continue;
        if (best < 0) { best = i; continue; }
        {
            long ki = key1(alg, p, rem, i), kb = key1(alg, p, rem, best);
            if (ki < kb) best = i;
            else if (ki == kb) {
                if (i == cur) best = i;
                else if (best != cur && p[i].arrival < p[best].arrival) best = i;
            }
        }
    }
    return best;
}

/* FCFS, SJF, SRTF and preemptive priority share one tick-by-tick loop. */
static int run_simple(int alg, const Proc *p, int n, SchedResult *r, int *rem, int *first)
{
    int t = 0, done = 0, cur = -1;
    int preemptive = (alg == A_SRTF || alg == A_PRIO);
    while (done < n) {
        int next;
        if (t >= MAX_TICKS) return -1;
        next = (!preemptive && cur >= 0) ? cur : pick(alg, p, n, rem, t, cur);
        if (next < 0) {
            if (span(r, -1, t, t + 1)) return -1;
            t++;
            continue;
        }
        cur = next;
        if (first[cur] < 0) first[cur] = t;
        if (span(r, cur, t, t + 1)) return -1;
        rem[cur]--;
        t++;
        if (rem[cur] == 0) {
            r->st[cur].finish = t;
            done++;
            cur = -1;
        }
    }
    return 0;
}

/*
 * Round Robin. A process that arrives exactly when a quantum expires is
 * queued before the preempted process (the usual textbook convention).
 */
static int run_rr(const Proc *p, int n, int q, SchedResult *r, int *rem, int *first)
{
    enum { CAP = MAX_PROC + 1 };            /* a process is queued at most once */
    int queue[CAP], head = 0, tail = 0;
    int enq[MAX_PROC] = {0};
    int t = 0, done = 0, i;

    #define PUSHQ(who) (queue[tail] = (who), tail = (tail + 1) % CAP)
    #define ADMIT(upto) \
        for (i = 0; i < n; i++) \
            if (!enq[i] && p[i].arrival <= (upto)) { enq[i] = 1; PUSHQ(i); }

    ADMIT(0)
    while (done < n) {
        int cur, run;
        if (t >= MAX_TICKS) return -1;
        if (head == tail) {
            int nxt = -1;
            for (i = 0; i < n; i++)
                if (!enq[i] && (nxt < 0 || p[i].arrival < nxt)) nxt = p[i].arrival;
            if (nxt < 0) return -1;
            if (span(r, -1, t, nxt)) return -1;
            t = nxt;
            ADMIT(t)
            continue;
        }
        cur = queue[head];
        head = (head + 1) % CAP;
        if (first[cur] < 0) first[cur] = t;
        run = rem[cur] < q ? rem[cur] : q;
        if (span(r, cur, t, t + run)) return -1;
        t += run;
        rem[cur] -= run;
        ADMIT(t)
        if (rem[cur] > 0) {
            PUSHQ(cur);
        } else {
            r->st[cur].finish = t;
            done++;
        }
    }
    #undef ADMIT
    #undef PUSHQ
    return 0;
}

/*
 * Multilevel feedback queue with three levels:
 *   level 0: quantum q, level 1: quantum 2q, level 2: FCFS.
 * New processes enter level 0. A process that uses its whole quantum is
 * demoted. A process is preempted (keeping its level) when a higher level
 * becomes non-empty.
 */
static int run_mlfq(const Proc *p, int n, int q, SchedResult *r, int *rem, int *first)
{
    int quant[3];
    int qu[3][MAX_PROC], qn[3] = {0, 0, 0};
    int lvl[MAX_PROC];
    int t = 0, done = 0, cur = -1, slice = 0, i, l;
    quant[0] = q; quant[1] = 2 * q; quant[2] = 0;

    #define PUSH(level, who) (qu[level][qn[level]++] = (who))
    #define ADMIT_AT(when) \
        for (i = 0; i < n; i++) if (p[i].arrival == (when)) { lvl[i] = 0; PUSH(0, i); }

    ADMIT_AT(0)
    while (done < n) {
        if (t >= MAX_TICKS) return -1;
        if (cur >= 0) {
            for (l = 0; l < lvl[cur]; l++)
                if (qn[l] > 0) { PUSH(lvl[cur], cur); cur = -1; break; }
        }
        if (cur < 0) {
            for (l = 0; l < 3 && cur < 0; l++) {
                if (qn[l] > 0) {
                    cur = qu[l][0];
                    memmove(qu[l], qu[l] + 1, (size_t)(qn[l] - 1) * sizeof(int));
                    qn[l]--;
                    slice = 0;
                }
            }
        }
        if (cur < 0) {
            if (span(r, -1, t, t + 1)) return -1;
            t++;
            ADMIT_AT(t)
            continue;
        }
        if (first[cur] < 0) first[cur] = t;
        if (span(r, cur, t, t + 1)) return -1;
        rem[cur]--;
        slice++;
        t++;
        ADMIT_AT(t)
        if (rem[cur] == 0) {
            r->st[cur].finish = t;
            done++;
            cur = -1;
        } else if (lvl[cur] < 2 && slice >= quant[lvl[cur]]) {
            lvl[cur]++;
            PUSH(lvl[cur], cur);
            cur = -1;
        }
    }
    #undef PUSH
    #undef ADMIT_AT
    return 0;
}

int sched_run(const char *algo, const Proc *p, int n, int quantum, SchedResult *out)
{
    int alg = algo_id(algo), i, rem[MAX_PROC], first[MAX_PROC], rc = 0;
    long sum_burst = 0;
    int max_arrival = 0;

    if (alg < 0) return SCHED_BAD_ALGO;
    if (n < 1 || n > MAX_PROC) return SCHED_BAD_INPUT;
    for (i = 0; i < n; i++) {
        if (p[i].burst < 1 || p[i].arrival < 0) return SCHED_BAD_INPUT;
        sum_burst += p[i].burst;
        if (p[i].arrival > max_arrival) max_arrival = p[i].arrival;
    }
    if (sum_burst + max_arrival >= MAX_TICKS) return SCHED_BAD_INPUT;
    if (quantum < 1) quantum = sched_default_quantum(algo);
    if ((alg == A_RR || alg == A_MLFQ) && quantum < 1) return SCHED_BAD_INPUT;

    memset(out, 0, sizeof *out);
    out->algo = algo;
    out->quantum = (alg == A_RR || alg == A_MLFQ) ? quantum : 0;
    out->n = n;
    for (i = 0; i < n; i++) { rem[i] = p[i].burst; first[i] = -1; }

    if (alg == A_RR)        rc = run_rr(p, n, quantum, out, rem, first);
    else if (alg == A_MLFQ) rc = run_mlfq(p, n, quantum, out, rem, first);
    else                    rc = run_simple(alg, p, n, out, rem, first);
    if (rc) return SCHED_BAD_INPUT;

    {
        double sw = 0, st = 0, sr = 0;
        int busy = 0, dispatches = 0;
        for (i = 0; i < n; i++) {
            ProcStat *s = &out->st[i];
            s->start = first[i];
            s->turnaround = s->finish - p[i].arrival;
            s->waiting = s->turnaround - p[i].burst;
            s->response = s->start - p[i].arrival;
            sw += s->waiting; st += s->turnaround; sr += s->response;
            if (s->finish > out->makespan) out->makespan = s->finish;
        }
        for (i = 0; i < out->nseg; i++) {
            if (out->seg[i].pid >= 0) {
                busy += out->seg[i].end - out->seg[i].start;
                dispatches++;
            }
        }
        out->avg_wait = sw / n;
        out->avg_turn = st / n;
        out->avg_resp = sr / n;
        out->cpu_util = out->makespan ? 100.0 * busy / out->makespan : 0.0;
        out->throughput = out->makespan ? (double)n / out->makespan : 0.0;
        out->switches = dispatches > 0 ? dispatches - 1 : 0;
    }
    return SCHED_OK;
}
