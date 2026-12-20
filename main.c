/*
 * OSight command line interface.
 *
 *   osight sched  <fcfs|sjf|srtf|prio|rr|mlfq|all> [-q N] [-f FILE] [--json]
 *   osight page   <fifo|lru|opt|clock|all> [-n FRAMES] [-r "1,2,3"] [--json]
 *   osight belady [--json]
 *   osight banker [-f FILE] [--req PID a b c ...] [--json]
 *   osight sync   <race|pc|phil|all>   (real POSIX threads: races, semaphores, deadlock)
 *   osight export            (everything as a JavaScript file for the dashboard)
 *   osight demo              (a guided tour of every module)
 */
#include "osight.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* ---------------------------------------------------------------- */
/* Built-in sample data (classic textbook examples)                  */
/* ---------------------------------------------------------------- */

static const Proc SAMPLE_PROCS[] = {
    {"P1", 0, 8, 2}, {"P2", 1, 4, 4}, {"P3", 2, 9, 1}, {"P4", 3, 5, 3},
};
#define SAMPLE_N 4

static const int SAMPLE_REF[] = {7,0,1,2,0,3,0,4,2,3,0,3,2,1,2,0,1,7,0,1};
#define SAMPLE_REF_N 20

static const int BELADY_REF[] = {1,2,3,4,1,2,5,1,2,3,4,5};
#define BELADY_N 12

static void sample_bank(BankState *s)
{
    static const int alloc[5][3] = {{0,1,0},{2,0,0},{3,0,2},{2,1,1},{0,0,2}};
    static const int max[5][3]   = {{7,5,3},{3,2,2},{9,0,2},{2,2,2},{4,3,3}};
    int i, j;
    memset(s, 0, sizeof *s);
    s->n = 5; s->m = 3;
    for (i = 0; i < 5; i++)
        for (j = 0; j < 3; j++) { s->alloc[i][j] = alloc[i][j]; s->max[i][j] = max[i][j]; }
    s->avail[0] = 3; s->avail[1] = 3; s->avail[2] = 2;
}

/* ---------------------------------------------------------------- */
/* Input parsing                                                     */
/* ---------------------------------------------------------------- */

static int load_workload(const char *path, Proc *p)
{
    FILE *f = fopen(path, "r");
    char line[256];
    int n = 0;
    if (!f) { fprintf(stderr, "osight: cannot open %s\n", path); return -1; }
    while (fgets(line, sizeof line, f)) {
        char name[32];
        int a, b, pr = 0, got;
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        got = sscanf(line, "%31s %d %d %d", name, &a, &b, &pr);
        if (got < 3) continue;
        if (n >= MAX_PROC) { fprintf(stderr, "osight: too many processes (max %d)\n", MAX_PROC); fclose(f); return -1; }
        strncpy(p[n].name, name, sizeof p[n].name - 1);
        p[n].name[sizeof p[n].name - 1] = 0;
        p[n].arrival = a; p[n].burst = b; p[n].priority = pr;
        n++;
    }
    fclose(f);
    return n;
}

static int parse_ref(const char *s, int *ref)
{
    int n = 0;
    while (*s) {
        while (*s && !isdigit((unsigned char)*s)) s++;
        if (!*s) break;
        if (n >= MAX_REF) return -1;
        ref[n++] = (int)strtol(s, (char **)&s, 10);
    }
    return n;
}

/* Reads integers, skipping '#' comments. */
static int next_int(FILE *f, int *out)
{
    int c;
    for (;;) {
        c = fgetc(f);
        if (c == EOF) return 0;
        if (c == '#') { while ((c = fgetc(f)) != '\n' && c != EOF) {} continue; }
        if (isdigit(c) || c == '-') { ungetc(c, f); return fscanf(f, "%d", out) == 1; }
    }
}

static int load_bank(const char *path, BankState *s)
{
    FILE *f = fopen(path, "r");
    int i, j;
    if (!f) { fprintf(stderr, "osight: cannot open %s\n", path); return -1; }
    memset(s, 0, sizeof *s);
    if (!next_int(f, &s->n) || !next_int(f, &s->m) ||
        s->n < 1 || s->n > MAX_BANK_P || s->m < 1 || s->m > MAX_RES) goto bad;
    for (j = 0; j < s->m; j++) if (!next_int(f, &s->avail[j])) goto bad;
    for (i = 0; i < s->n; i++) {
        for (j = 0; j < s->m; j++) if (!next_int(f, &s->alloc[i][j])) goto bad;
        for (j = 0; j < s->m; j++) if (!next_int(f, &s->max[i][j])) goto bad;
    }
    fclose(f);
    return 0;
bad:
    fclose(f);
    fprintf(stderr, "osight: malformed banker file %s\n", path);
    return -1;
}

/* ---------------------------------------------------------------- */
/* Text output                                                       */
/* ---------------------------------------------------------------- */

static void print_gantt(const SchedResult *r, const Proc *p)
{
    int i, k;
    printf("  Gantt  ");
    for (i = 0; i < r->nseg; i++) {
        const Seg *s = &r->seg[i];
        int w = (s->end - s->start) * 2;
        const char *name = s->pid < 0 ? "idle" : p[s->pid].name;
        int len = (int)strlen(name);
        if (w < len + 2) w = len + 2;
        printf("|%s", name);
        for (k = len; k < w - 1; k++) putchar(s->pid < 0 ? '.' : '-');
    }
    printf("|\n  Time   ");
    for (i = 0; i < r->nseg; i++) {
        const Seg *s = &r->seg[i];
        int w = (s->end - s->start) * 2, len;
        const char *name = s->pid < 0 ? "idle" : p[s->pid].name;
        char buf[16];
        len = (int)strlen(name);
        if (w < len + 2) w = len + 2;
        snprintf(buf, sizeof buf, "%d", s->start);
        printf("%-*s", w, buf);
    }
    printf("%d\n", r->makespan);
}

static void print_sched(const SchedResult *r, const Proc *p)
{
    int i;
    printf("\n== %s", sched_title(r->algo));
    if (r->quantum) printf("  (quantum %d)", r->quantum);
    printf(" ==\n");
    print_gantt(r, p);
    printf("\n  %-6s %7s %6s %4s | %6s %7s %5s %11s %8s\n",
           "Proc", "Arrival", "Burst", "Pri", "Start", "Finish", "Wait", "Turnaround", "Response");
    for (i = 0; i < r->n; i++) {
        const ProcStat *s = &r->st[i];
        printf("  %-6s %7d %6d %4d | %6d %7d %5d %11d %8d\n", p[i].name, p[i].arrival,
               p[i].burst, p[i].priority, s->start, s->finish, s->waiting, s->turnaround, s->response);
    }
    printf("\n  Avg waiting %.2f | Avg turnaround %.2f | Avg response %.2f\n",
           r->avg_wait, r->avg_turn, r->avg_resp);
    printf("  CPU utilisation %.1f%% | Throughput %.3f proc/unit | Context switches %d\n",
           r->cpu_util, r->throughput, r->switches);
}

static void print_page(const PageResult *r)
{
    int i, j;
    printf("\n== %s, %d frames ==\n  Ref   ", page_title(r->algo), r->nframes);
    for (i = 0; i < r->nref; i++) printf("%3d", r->step[i].page);
    for (j = 0; j < r->nframes; j++) {
        printf("\n  F%-2d   ", j + 1);
        for (i = 0; i < r->nref; i++) {
            int v = r->step[i].frames[j];
            if (v < 0) printf("  -"); else printf("%3d", v);
        }
    }
    printf("\n  Fault ");
    for (i = 0; i < r->nref; i++) printf("  %c", r->step[i].fault ? 'X' : ' ');
    printf("\n\n  Faults %d | Hits %d | Fault rate %.1f%%\n",
           r->faults, r->hits, 100.0 * r->fault_rate);
}

static const char *bank_msg(int rc)
{
    switch (rc) {
    case BANK_GRANTED:      return "GRANTED (state stays safe)";
    case BANK_EXCEEDS_NEED: return "DENIED: exceeds declared maximum";
    case BANK_MUST_WAIT:    return "WAIT: resources not available";
    case BANK_UNSAFE:       return "DENIED: would leave the system in an UNSAFE state";
    default:                return "invalid request";
    }
}

static void print_bank(const BankState *s)
{
    int i, j, seq[MAX_BANK_P], safe = bank_safe(s, seq);
    printf("\n== Banker's algorithm: %d processes, %d resource types ==\n", s->n, s->m);
    printf("  %-5s %-12s %-12s %-12s\n", "Proc", "Allocation", "Max", "Need");
    for (i = 0; i < s->n; i++) {
        printf("  P%-4d ", i);
        for (j = 0; j < s->m; j++) printf("%2d ", s->alloc[i][j]);
        printf("%*s", 12 - 3 * s->m + 1, "");
        for (j = 0; j < s->m; j++) printf("%2d ", s->max[i][j]);
        printf("%*s", 12 - 3 * s->m + 1, "");
        for (j = 0; j < s->m; j++) printf("%2d ", s->max[i][j] - s->alloc[i][j]);
        printf("\n");
    }
    printf("  Available:");
    for (j = 0; j < s->m; j++) printf(" %d", s->avail[j]);
    printf("\n  State: %s", safe ? "SAFE, sequence <" : "UNSAFE (possible deadlock)");
    if (safe) {
        for (i = 0; i < s->n; i++) printf("%sP%d", i ? ", " : "", seq[i]);
        printf(">");
    }
    printf("\n");
}

/* ---------------------------------------------------------------- */
/* JSON output                                                       */
/* ---------------------------------------------------------------- */

static void json_sched(FILE *o, const SchedResult *r, const Proc *p)
{
    int i;
    fprintf(o, "{\"algo\":\"%s\",\"title\":\"%s\",\"quantum\":%d,\"gantt\":[", r->algo, sched_title(r->algo), r->quantum);
    for (i = 0; i < r->nseg; i++) {
        const Seg *s = &r->seg[i];
        fprintf(o, "%s{\"pid\":%d,\"name\":\"%s\",\"start\":%d,\"end\":%d}", i ? "," : "", s->pid,
                s->pid < 0 ? "idle" : p[s->pid].name, s->start, s->end);
    }
    fprintf(o, "],\"procs\":[");
    for (i = 0; i < r->n; i++) {
        const ProcStat *s = &r->st[i];
        fprintf(o, "%s{\"name\":\"%s\",\"arrival\":%d,\"burst\":%d,\"priority\":%d,\"start\":%d,"
                   "\"finish\":%d,\"waiting\":%d,\"turnaround\":%d,\"response\":%d}",
                i ? "," : "", p[i].name, p[i].arrival, p[i].burst, p[i].priority,
                s->start, s->finish, s->waiting, s->turnaround, s->response);
    }
    fprintf(o, "],\"avg_wait\":%.4f,\"avg_turnaround\":%.4f,\"avg_response\":%.4f,"
               "\"cpu_util\":%.2f,\"throughput\":%.4f,\"makespan\":%d,\"switches\":%d}",
            r->avg_wait, r->avg_turn, r->avg_resp, r->cpu_util, r->throughput, r->makespan, r->switches);
}

static void json_page(FILE *o, const PageResult *r)
{
    int i, j;
    fprintf(o, "{\"algo\":\"%s\",\"title\":\"%s\",\"frames\":%d,\"faults\":%d,\"hits\":%d,\"steps\":[",
            r->algo, page_title(r->algo), r->nframes, r->faults, r->hits);
    for (i = 0; i < r->nref; i++) {
        const PageStep *s = &r->step[i];
        fprintf(o, "%s{\"page\":%d,\"fault\":%s,\"victim\":%d,\"frames\":[", i ? "," : "",
                s->page, s->fault ? "true" : "false", s->victim);
        for (j = 0; j < r->nframes; j++) fprintf(o, "%s%d", j ? "," : "", s->frames[j]);
        fprintf(o, "]}");
    }
    fprintf(o, "]}");
}

static void json_ints(FILE *o, const int *v, int n)
{
    int i;
    fputc('[', o);
    for (i = 0; i < n; i++) fprintf(o, "%s%d", i ? "," : "", v[i]);
    fputc(']', o);
}

static void json_bank(FILE *o, const BankState *s)
{
    int i, seq[MAX_BANK_P], safe = bank_safe(s, seq);
    fprintf(o, "{\"n\":%d,\"m\":%d,\"available\":", s->n, s->m);
    json_ints(o, s->avail, s->m);
    fprintf(o, ",\"processes\":[");
    for (i = 0; i < s->n; i++) {
        int need[MAX_RES], j;
        for (j = 0; j < s->m; j++) need[j] = s->max[i][j] - s->alloc[i][j];
        fprintf(o, "%s{\"name\":\"P%d\",\"alloc\":", i ? "," : "", i);
        json_ints(o, s->alloc[i], s->m);
        fprintf(o, ",\"max\":");
        json_ints(o, s->max[i], s->m);
        fprintf(o, ",\"need\":");
        json_ints(o, need, s->m);
        fputc('}', o);
    }
    fprintf(o, "],\"safe\":%s,\"sequence\":", safe ? "true" : "false");
    json_ints(o, seq, safe ? s->n : 0);
    fputc('}', o);
}

/* ---------------------------------------------------------------- */
/* Commands                                                          */
/* ---------------------------------------------------------------- */

static int usage(void)
{
    fputs(
"OSight - operating-system algorithm simulator\n\n"
"usage:\n"
"  osight sched  <fcfs|sjf|srtf|prio|rr|mlfq|all> [-q N] [-f FILE] [--json]\n"
"  osight page   <fifo|lru|opt|clock|all> [-n FRAMES] [-r \"7,0,1,...\"] [--json]\n"
"  osight belady [--json]\n"
"  osight banker [-f FILE] [--req PID r1 r2 ...]... [--json]\n"
"  osight sync   <race|pc|phil|all> [-t N] [-n N] [-p N] [-c N] [-b N] [-m N] [--json]\n"
"  osight export > web/data.js\n"
"  osight demo\n", stderr);
    return 2;
}

static int cmd_sched(int argc, char **argv)
{
    Proc procs[MAX_PROC];
    int n = SAMPLE_N, q = 0, json = 0, i, rc = 0;
    const char *which, *file = 0;
    static SchedResult res;

    if (argc < 1) return usage();
    which = argv[0];
    memcpy(procs, SAMPLE_PROCS, sizeof SAMPLE_PROCS);
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-q") && i + 1 < argc) q = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-f") && i + 1 < argc) file = argv[++i];
        else if (!strcmp(argv[i], "--json")) json = 1;
        else return usage();
    }
    if (file) { n = load_workload(file, procs); if (n < 1) return 1; }

    if (json && !strcmp(which, "all")) putchar('[');
    for (i = 0; SCHED_ALGOS[i]; i++) {
        if (strcmp(which, "all") && strcmp(which, SCHED_ALGOS[i])) continue;
        if (sched_run(SCHED_ALGOS[i], procs, n, q, &res) != SCHED_OK) {
            fprintf(stderr, "osight: invalid workload or quantum\n");
            return 1;
        }
        if (json) { if (rc) putchar(','); json_sched(stdout, &res, procs); }
        else print_sched(&res, procs);
        rc++;
    }
    if (json && !strcmp(which, "all")) putchar(']');
    if (json) putchar('\n');
    if (!rc) { fprintf(stderr, "osight: unknown algorithm '%s'\n", which); return 1; }
    return 0;
}

static int cmd_page(int argc, char **argv)
{
    int ref[MAX_REF], nref = SAMPLE_REF_N, nframes = 3, json = 0, i, shown = 0;
    const char *which;
    static PageResult res;

    if (argc < 1) return usage();
    which = argv[0];
    memcpy(ref, SAMPLE_REF, sizeof SAMPLE_REF);
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-n") && i + 1 < argc) nframes = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-r") && i + 1 < argc) {
            nref = parse_ref(argv[++i], ref);
            if (nref < 1) { fprintf(stderr, "osight: bad reference string\n"); return 1; }
        } else if (!strcmp(argv[i], "--json")) json = 1;
        else return usage();
    }
    if (json && !strcmp(which, "all")) putchar('[');
    for (i = 0; PAGE_ALGOS[i]; i++) {
        if (strcmp(which, "all") && strcmp(which, PAGE_ALGOS[i])) continue;
        if (page_run(PAGE_ALGOS[i], ref, nref, nframes, &res) != PAGE_OK) {
            fprintf(stderr, "osight: invalid reference string or frame count (1-%d)\n", MAX_FRAMES);
            return 1;
        }
        if (json) { if (shown) putchar(','); json_page(stdout, &res); }
        else print_page(&res);
        shown++;
    }
    if (json && !strcmp(which, "all")) putchar(']');
    if (json) putchar('\n');
    if (!shown) { fprintf(stderr, "osight: unknown algorithm '%s'\n", which); return 1; }
    return 0;
}

#define BELADY_MAXF 7

static void belady_series(FILE *o)
{
    static PageResult res;
    int a, f;
    fprintf(o, "{\"ref\":");
    json_ints(o, BELADY_REF, BELADY_N);
    fprintf(o, ",\"frames\":[1,2,3,4,5,6,7],\"series\":[");
    for (a = 0; PAGE_ALGOS[a]; a++) {
        if (!strcmp(PAGE_ALGOS[a], "clock")) continue;
        fprintf(o, "%s{\"algo\":\"%s\",\"faults\":[", a ? "," : "", PAGE_ALGOS[a]);
        for (f = 1; f <= BELADY_MAXF; f++) {
            page_run(PAGE_ALGOS[a], BELADY_REF, BELADY_N, f, &res);
            fprintf(o, "%s%d", f > 1 ? "," : "", res.faults);
        }
        fprintf(o, "]}");
    }
    fprintf(o, "]}");
}

static int cmd_belady(int argc, char **argv)
{
    static PageResult a, b;
    int json = (argc > 0 && !strcmp(argv[0], "--json"));
    int f;
    if (json) { belady_series(stdout); putchar('\n'); return 0; }
    printf("\nBelady's anomaly: reference string 1 2 3 4 1 2 5 1 2 3 4 5\n");
    printf("More frames should never mean more faults... but with FIFO it can.\n\n");
    printf("  %-8s %-8s %-8s\n", "Frames", "FIFO", "LRU");
    for (f = 1; f <= BELADY_MAXF; f++) {
        page_run("fifo", BELADY_REF, BELADY_N, f, &a);
        page_run("lru", BELADY_REF, BELADY_N, f, &b);
        printf("  %-8d %-8d %-8d%s\n", f, a.faults, b.faults,
               f == 4 ? "  <-- FIFO got WORSE with a 4th frame (9 -> 10)" : "");
    }
    printf("\nLRU is a stack algorithm: its fault count never increases with more frames.\n");
    return 0;
}

static void print_bank_summary(const BankState *s)
{
    int i, j, seq[MAX_BANK_P], safe = bank_safe(s, seq);
    printf("  Available:");
    for (j = 0; j < s->m; j++) printf(" %d", s->avail[j]);
    printf("  |  %s", safe ? "SAFE, sequence <" : "UNSAFE (possible deadlock)");
    if (safe) {
        for (i = 0; i < s->n; i++) printf("%sP%d", i ? ", " : "", seq[i]);
        printf(">");
    }
    printf("\n");
}

#define MAX_REQS 8

static int cmd_banker(int argc, char **argv)
{
    BankState s;
    const char *file = 0;
    int json = 0, i, k, nreqs = 0, pid[MAX_REQS], req[MAX_REQS][MAX_RES], nreq[MAX_REQS];

    sample_bank(&s);
    for (i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "-f") && i + 1 < argc) file = argv[++i];
        else if (!strcmp(argv[i], "--json")) json = 1;
        else if (!strcmp(argv[i], "--req") && i + 1 < argc && nreqs < MAX_REQS) {
            pid[nreqs] = atoi(argv[++i]);
            nreq[nreqs] = 0;
            while (i + 1 < argc && isdigit((unsigned char)argv[i + 1][0]) && nreq[nreqs] < MAX_RES)
                req[nreqs][nreq[nreqs]++] = atoi(argv[++i]);
            nreqs++;
        } else return usage();
    }
    if (file && load_bank(file, &s)) return 1;
    if (json) { json_bank(stdout, &s); putchar('\n'); return 0; }
    print_bank(&s);
    for (k = 0; k < nreqs; k++) {
        int rc;
        if (nreq[k] != s.m) { fprintf(stderr, "osight: --req needs %d numbers\n", s.m); return 1; }
        rc = bank_request(&s, pid[k], req[k]);
        printf("\n  Request by P%d for <", pid[k]);
        for (i = 0; i < nreq[k]; i++) printf("%s%d", i ? " " : "", req[k][i]);
        printf(">: %s\n", bank_msg(rc));
        print_bank_summary(&s);
    }
    return 0;
}


/* ---------------------------------------------------------------- */
/* Synchronization demos (real threads)                              */
/* ---------------------------------------------------------------- */

static void print_race(const RaceResult *r)
{
    long lost = r->expected - r->unsafe_total;
    printf("\n== Race condition: %d threads x %ld increments of one shared counter ==\n", r->threads, r->per_thread);
    printf("  Expected total      %ld\n", r->expected);
    printf("  Without a lock      %ld   (%ld updates lost, %.1f%%)\n", r->unsafe_total, lost, 100.0 * lost / r->expected);
    printf("  With a mutex        %ld   (%s)\n", r->safe_total, r->safe_total == r->expected ? "exact" : "WRONG");
    printf("  Each unlocked thread reads, adds one and writes back; two threads that read the same\n"
           "  value both write value+1, so one increment vanishes. The mutex makes the three steps\n"
           "  one indivisible critical section.\n");
}

static void print_pc(const PCResult *r)
{
    printf("\n== Producer-consumer: %d producers, %d consumers, buffer of %d slot%s, %d items each ==\n",
           r->producers, r->consumers, r->capacity, r->capacity == 1 ? "" : "s", r->items_per_producer);
    printf("  Produced %ld | Consumed %ld | Max buffer occupancy %d of %d\n",
           r->produced, r->consumed, r->max_occupancy, r->capacity);
    printf("  Duplicates %ld | Missing %ld | Order violations %ld | Buffer overflow/underflow %ld\n",
           r->duplicates, r->missing, r->order_violations, r->bound_violations);
    printf("  Semaphores 'empty' and 'full' make producers wait when the buffer is full and consumers\n"
           "  wait when it is empty; the mutex protects the buffer indices.\n");
    printf("  RESULT: %s\n", r->ok ? "every invariant held" : "INVARIANT VIOLATED");
}

static void print_phil(const PhilResult *r)
{
    int i;
    printf("\n== Dining philosophers (%d), %s ==\n", r->n,
           r->ordered ? "ordered: always pick up the lower-numbered fork first"
                      : "naive: pick up the left fork, then the right");
    for (i = 0; i < r->n; i++) {
        if (r->ordered)
            printf("  Philosopher %d ate %d meals\n", i, r->meals[i]);
        else
            printf("  Philosopher %d holds fork %d, waits for fork %d: %s\n", i, i, (i + 1) % r->n,
                   r->stuck[i] ? "TIMED OUT" : "got it");
    }
    if (r->deadlocked)
        printf("  RESULT: DEADLOCK detected. Circular wait: every philosopher holds one fork and needs the next.\n");
    else if (r->ordered)
        printf("  RESULT: no deadlock. Numbering the forks breaks the circular-wait condition.\n");
    else
        printf("  RESULT: no deadlock this time\n");
}

static void json_race(FILE *o, const RaceResult *r)
{
    fprintf(o, "{\"threads\":%d,\"per_thread\":%ld,\"expected\":%ld,\"unsafe_total\":%ld,\"safe_total\":%ld}",
            r->threads, r->per_thread, r->expected, r->unsafe_total, r->safe_total);
}

static void json_pc(FILE *o, const PCResult *r)
{
    fprintf(o, "{\"producers\":%d,\"consumers\":%d,\"items_per_producer\":%d,\"capacity\":%d,\"produced\":%ld,"
               "\"consumed\":%ld,\"max_occupancy\":%d,\"duplicates\":%ld,\"missing\":%ld,"
               "\"order_violations\":%ld,\"bound_violations\":%ld,\"ok\":%s}",
            r->producers, r->consumers, r->items_per_producer, r->capacity, r->produced, r->consumed,
            r->max_occupancy, r->duplicates, r->missing, r->order_violations, r->bound_violations,
            r->ok ? "true" : "false");
}

static void json_phil(FILE *o, const PhilResult *r)
{
    int i;
    fprintf(o, "{\"n\":%d,\"ordered\":%s,\"meals_each\":%d,\"deadlocked\":%s,\"meals\":[", r->n,
            r->ordered ? "true" : "false", r->meals_each, r->deadlocked ? "true" : "false");
    for (i = 0; i < r->n; i++) fprintf(o, "%s%d", i ? "," : "", r->meals[i]);
    fprintf(o, "],\"stuck\":[");
    for (i = 0; i < r->n; i++) fprintf(o, "%s%d", i ? "," : "", r->stuck[i]);
    fprintf(o, "]}");
}

static int sync_fail(const char *what, int rc)
{
    fprintf(stderr, rc == SYNC_BAD_INPUT ? "osight: invalid %s parameters\n"
                                         : "osight: could not run %s (thread or semaphore error)\n", what);
    return 1;
}

static int cmd_sync(int argc, char **argv)
{
    const char *which;
    int threads = 4, producers = 3, consumers = 2, cap = 4, meals = 200, json = 0, i, shown = 0, rc, all;
    long n_arg = 0;      /* -n: increments per thread (race), items per producer (pc), philosophers (phil) */
    RaceResult rr; PCResult pr; PhilResult a, b;

    if (argc < 1) return usage();
    which = argv[0];
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--json")) json = 1;
        else if (i + 1 < argc && !strcmp(argv[i], "-t")) threads = atoi(argv[++i]);
        else if (i + 1 < argc && !strcmp(argv[i], "-p")) producers = atoi(argv[++i]);
        else if (i + 1 < argc && !strcmp(argv[i], "-c")) consumers = atoi(argv[++i]);
        else if (i + 1 < argc && !strcmp(argv[i], "-b")) cap = atoi(argv[++i]);
        else if (i + 1 < argc && !strcmp(argv[i], "-m")) meals = atoi(argv[++i]);
        else if (i + 1 < argc && !strcmp(argv[i], "-n")) n_arg = atol(argv[++i]);
        else return usage();
    }
    all = !strcmp(which, "all");
    if (!all && strcmp(which, "race") && strcmp(which, "pc") && strcmp(which, "phil")) {
        fprintf(stderr, "osight: unknown sync demo '%s'\n", which);
        return 1;
    }
    if (json) putchar('[');
    if (all || !strcmp(which, "race")) {
        rc = sync_race(threads, n_arg ? n_arg : 100000, &rr);
        if (rc) return sync_fail("race", rc);
        if (json) json_race(stdout, &rr); else print_race(&rr);
        shown++;
    }
    if (all || !strcmp(which, "pc")) {
        rc = sync_producer_consumer(producers, consumers, n_arg ? (int)n_arg : 1000, cap, &pr);
        if (rc) return sync_fail("producer-consumer", rc);
        if (json) { if (shown) putchar(','); json_pc(stdout, &pr); } else print_pc(&pr);
        shown++;
    }
    if (all || !strcmp(which, "phil")) {
        int n = n_arg ? (int)n_arg : 5;
        rc = sync_philosophers(n, meals, 0, &a);
        if (rc) return sync_fail("philosophers", rc);
        rc = sync_philosophers(n, meals, 1, &b);
        if (rc) return sync_fail("philosophers", rc);
        if (json) { if (shown) putchar(','); json_phil(stdout, &a); putchar(','); json_phil(stdout, &b); }
        else { print_phil(&a); print_phil(&b); }
    }
    if (json) { putchar(']'); putchar('\n'); }
    return 0;
}

static int cmd_export(void)
{
    static SchedResult sr;
    static PageResult pr;
    BankState b;
    int i, first = 0, rc;

    puts("/* Generated by `osight export` - do not edit by hand. */");
    printf("window.OSIGHT = {\"sched\":[");
    for (i = 0; SCHED_ALGOS[i]; i++) {
        sched_run(SCHED_ALGOS[i], SAMPLE_PROCS, SAMPLE_N, 0, &sr);
        printf("%s", first++ ? "," : "");
        json_sched(stdout, &sr, SAMPLE_PROCS);
    }
    printf("],\"paging\":{\"ref\":");
    json_ints(stdout, SAMPLE_REF, SAMPLE_REF_N);
    printf(",\"results\":[");
    first = 0;
    for (i = 0; PAGE_ALGOS[i]; i++) {
        page_run(PAGE_ALGOS[i], SAMPLE_REF, SAMPLE_REF_N, 3, &pr);
        printf("%s", first++ ? "," : "");
        json_page(stdout, &pr);
    }
    printf("]},\"belady\":");
    belady_series(stdout);
    printf(",\"banker\":");
    sample_bank(&b);
    json_bank(stdout, &b);
    printf(",\"requests\":[");
    /* Replay the textbook request scenario: P1 (1,0,2), then P4 (3,3,0), then P0 (0,2,0). */
    {
        static const struct { int pid, r[3]; } scen[3] = {{1, {1, 0, 2}}, {4, {3, 3, 0}}, {0, {0, 2, 0}}};
        for (i = 0; i < 3; i++) {
            rc = bank_request(&b, scen[i].pid, scen[i].r);
            printf("%s{\"pid\":%d,\"req\":[%d,%d,%d],\"result\":%d,\"message\":\"%s\"}", i ? "," : "",
                   scen[i].pid, scen[i].r[0], scen[i].r[1], scen[i].r[2], rc, bank_msg(rc));
        }
    }
    printf("],\"sync\":");
    {
        RaceResult rr; PCResult pr; PhilResult na, od;
        if (sync_race(4, 100000, &rr) || sync_producer_consumer(3, 2, 1000, 4, &pr) ||
            sync_philosophers(5, 200, 0, &na) || sync_philosophers(5, 200, 1, &od)) {
            fprintf(stderr, "osight: sync demos failed during export\n");
            return 1;
        }
        printf("{\"race\":"); json_race(stdout, &rr);
        printf(",\"pc\":"); json_pc(stdout, &pr);
        printf(",\"philosophers\":{\"naive\":"); json_phil(stdout, &na);
        printf(",\"ordered\":"); json_phil(stdout, &od);
        printf("}}");
    }
    printf("};\n");
    return 0;
}

static int cmd_demo(void)
{
    char *a1[] = {"all"};
    char *a2[] = {"belady"};
    char *a3[] = {"--req", "1", "1", "0", "2", "--req", "0", "0", "2", "0"};
    char *a4[] = {"all"};
    char *a5[] = {"all"};
    printf("##### 1/5  CPU scheduling #####\n");
    cmd_sched(1, a1);
    printf("\n##### 2/5  Page replacement #####\n");
    cmd_page(1, a4);
    printf("\n##### 3/5  Belady's anomaly #####\n");
    cmd_belady(0, a2);
    printf("\n##### 4/5  Deadlock avoidance #####\n");
    cmd_banker(10, a3);
    printf("\n##### 5/5  Synchronization with real threads #####\n");
    cmd_sync(1, a5);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) return usage();
    if (!strcmp(argv[1], "sched"))  return cmd_sched(argc - 2, argv + 2);
    if (!strcmp(argv[1], "page"))   return cmd_page(argc - 2, argv + 2);
    if (!strcmp(argv[1], "belady")) return cmd_belady(argc - 2, argv + 2);
    if (!strcmp(argv[1], "banker")) return cmd_banker(argc - 2, argv + 2);
    if (!strcmp(argv[1], "sync"))   return cmd_sync(argc - 2, argv + 2);
    if (!strcmp(argv[1], "export")) return cmd_export();
    if (!strcmp(argv[1], "demo"))   return cmd_demo();
    return usage();
}
