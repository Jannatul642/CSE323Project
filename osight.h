/*
 * OSight - CPU scheduling, page replacement and deadlock-avoidance simulator.
 * Public interface of the simulation engine (C99, no dependencies).
 */
#ifndef OSIGHT_H
#define OSIGHT_H

#define MAX_PROC    64
#define MAX_SEG     8192
#define MAX_TICKS   20000
#define MAX_REF     512
#define MAX_FRAMES  16
#define MAX_BANK_P  16
#define MAX_RES     8

/* ------------------------------------------------------------------ */
/* CPU scheduling                                                      */
/* ------------------------------------------------------------------ */

typedef struct {
    char name[16];
    int arrival;
    int burst;
    int priority;          /* lower number = higher priority */
} Proc;

typedef struct {
    int pid;               /* index into the process array, -1 = CPU idle */
    int start, end;        /* half-open interval [start, end) */
} Seg;

typedef struct {
    int start;             /* first time the process got the CPU */
    int finish;
    int waiting;           /* finish - arrival - burst */
    int turnaround;        /* finish - arrival */
    int response;          /* start - arrival */
} ProcStat;

typedef struct {
    const char *algo;
    int quantum;           /* base time quantum (rr, mlfq), else 0 */
    int n;
    Seg seg[MAX_SEG];
    int nseg;
    ProcStat st[MAX_PROC];
    double avg_wait, avg_turn, avg_resp;
    double cpu_util;       /* percent of [0, makespan) the CPU was busy */
    double throughput;     /* processes per time unit */
    int makespan;
    int switches;          /* dispatches of a process after the first one */
} SchedResult;

#define SCHED_OK        0
#define SCHED_BAD_ALGO -1
#define SCHED_BAD_INPUT -2

extern const char *const SCHED_ALGOS[];   /* NULL-terminated */
const char *sched_title(const char *algo);
int sched_default_quantum(const char *algo);
int sched_run(const char *algo, const Proc *p, int n, int quantum, SchedResult *out);

/* ------------------------------------------------------------------ */
/* Page replacement                                                    */
/* ------------------------------------------------------------------ */

typedef struct {
    int page;
    int fault;                 /* 1 = page fault, 0 = hit */
    int victim;                /* page evicted, -1 if none */
    int frames[MAX_FRAMES];    /* frame contents after the access, -1 = empty */
} PageStep;

typedef struct {
    const char *algo;
    int nframes, nref;
    PageStep step[MAX_REF];
    int faults, hits;
    double fault_rate;
} PageResult;

#define PAGE_OK         0
#define PAGE_BAD_ALGO  -1
#define PAGE_BAD_INPUT -2

extern const char *const PAGE_ALGOS[];    /* NULL-terminated */
const char *page_title(const char *algo);
int page_run(const char *algo, const int *ref, int nref, int nframes, PageResult *out);

/* ------------------------------------------------------------------ */
/* Banker's algorithm                                                  */
/* ------------------------------------------------------------------ */

typedef struct {
    int n, m;
    int alloc[MAX_BANK_P][MAX_RES];
    int max[MAX_BANK_P][MAX_RES];
    int avail[MAX_RES];
} BankState;

#define BANK_GRANTED        0
#define BANK_EXCEEDS_NEED   1   /* process asked for more than its declared maximum */
#define BANK_MUST_WAIT      2   /* not enough free resources right now */
#define BANK_UNSAFE         3   /* granting would leave the system in an unsafe state */
#define BANK_BAD_INPUT     -1

/* Returns 1 and fills seq[0..n-1] if the state is safe, otherwise 0. */
int bank_safe(const BankState *s, int *seq);
/* On BANK_GRANTED the state is updated; otherwise it is left untouched. */
int bank_request(BankState *s, int pid, const int *req);

/* ------------------------------------------------------------------ */
/* Synchronization with real POSIX threads                             */
/* ------------------------------------------------------------------ */

#define PHIL_MAX 16

#define SYNC_OK         0
#define SYNC_BAD_INPUT -1
#define SYNC_SYS_ERROR -2   /* a thread or synchronization primitive could not be created */

typedef struct {
    int threads;
    long per_thread;
    long expected;          /* threads * per_thread */
    long unsafe_total;      /* read-modify-write with no lock: updates are lost */
    long safe_total;        /* same loop protected by a mutex: always == expected */
} RaceResult;

int sync_race(int threads, long per_thread, RaceResult *out);

typedef struct {
    int producers, consumers, items_per_producer, capacity;
    long produced, consumed;
    int max_occupancy;      /* highest number of items ever in the buffer */
    long duplicates;        /* items consumed more than once */
    long missing;           /* items never consumed */
    long order_violations;  /* a consumer saw one producer's items out of order */
    long bound_violations;  /* buffer count left [0, capacity] */
    int ok;                 /* 1 if every invariant held */
} PCResult;

/* Bounded buffer guarded by two counting semaphores (empty, full) and a mutex. */
int sync_producer_consumer(int producers, int consumers, int items_per_producer,
                           int capacity, PCResult *out);

typedef struct {
    int n;
    int ordered;            /* 1 = forks taken in global order, 0 = naive left-then-right */
    int meals_each;
    int meals[PHIL_MAX];    /* meals eaten by each philosopher */
    int stuck[PHIL_MAX];    /* 1 = timed out holding the left fork, waiting for the right */
    int deadlocked;         /* 1 if every philosopher was stuck (circular wait detected) */
} PhilResult;

/* ordered=0 provokes a circular wait and detects it with a timed lock instead of hanging. */
int sync_philosophers(int n, int meals_each, int ordered, PhilResult *out);

#endif
