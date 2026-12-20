/*
 * Synchronization demos built on real POSIX threads.
 *
 *   sync_race                 lost updates without a lock, exact total with one
 *   sync_producer_consumer    bounded buffer: counting semaphores + mutex
 *   sync_philosophers         circular wait detected (naive) vs avoided (ordered)
 *
 * Linux / glibc. Unnamed POSIX semaphores and barriers are used.
 */
#define _POSIX_C_SOURCE 200809L
#include "osight.h"
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_THREADS 16

/* ---------------------------------------------------------------- */
/* Race condition                                                    */
/* ---------------------------------------------------------------- */

typedef struct {
    long per_thread;
    long unsafe_counter;            /* accessed only through relaxed atomics */
    long safe_counter;
    pthread_mutex_t lock;
} RaceCtx;

/*
 * The unsafe loop is a read-modify-write split into a load and a store. It
 * yields between the two every 64 iterations so the lost updates also show up
 * on a single core. Relaxed atomics keep the program free of undefined
 * behaviour: this is a logic race (lost updates), not a C data race.
 */
static void *race_unsafe(void *arg)
{
    RaceCtx *c = arg;
    long i;
    for (i = 0; i < c->per_thread; i++) {
        long v = __atomic_load_n(&c->unsafe_counter, __ATOMIC_RELAXED);
        if ((i & 63) == 0) sched_yield();
        __atomic_store_n(&c->unsafe_counter, v + 1, __ATOMIC_RELAXED);
    }
    return 0;
}

static void *race_safe(void *arg)
{
    RaceCtx *c = arg;
    long i;
    for (i = 0; i < c->per_thread; i++) {
        pthread_mutex_lock(&c->lock);
        c->safe_counter++;
        pthread_mutex_unlock(&c->lock);
    }
    return 0;
}

static int run_threads(void *(*fn)(void *), void *ctx, int n)
{
    pthread_t t[MAX_THREADS];
    int i, started = 0, rc = SYNC_OK;
    for (i = 0; i < n; i++) {
        if (pthread_create(&t[i], 0, fn, ctx) != 0) { rc = SYNC_SYS_ERROR; break; }
        started++;
    }
    for (i = 0; i < started; i++) pthread_join(t[i], 0);
    return rc;
}

int sync_race(int threads, long per_thread, RaceResult *out)
{
    RaceCtx c;
    int rc;
    if (threads < 2 || threads > MAX_THREADS || per_thread < 1 || per_thread > 10000000L)
        return SYNC_BAD_INPUT;
    memset(&c, 0, sizeof c);
    c.per_thread = per_thread;
    pthread_mutex_init(&c.lock, 0);

    rc = run_threads(race_unsafe, &c, threads);
    if (rc == SYNC_OK) rc = run_threads(race_safe, &c, threads);
    pthread_mutex_destroy(&c.lock);

    out->threads = threads;
    out->per_thread = per_thread;
    out->expected = (long)threads * per_thread;
    out->unsafe_total = __atomic_load_n(&c.unsafe_counter, __ATOMIC_RELAXED);
    out->safe_total = c.safe_counter;
    return rc;
}

/* ---------------------------------------------------------------- */
/* Producer-consumer                                                 */
/* ---------------------------------------------------------------- */

typedef struct {
    int capacity, per_producer, producers;
    int *buf;
    int head, tail, count;
    sem_t empty, full;              /* free slots, filled slots */
    pthread_mutex_t lock;           /* protects buf, head, tail, count and the tallies */
    int max_occupancy;
    long bound_violations, produced, consumed, order_violations;
    unsigned char *seen;            /* seen[v] = times item v was consumed */
} PC;

typedef struct { PC *pc; int id; } PCArg;

static void pc_put(PC *pc, int v, int is_item)
{
    sem_wait(&pc->empty);
    pthread_mutex_lock(&pc->lock);
    pc->buf[pc->tail] = v;
    pc->tail = (pc->tail + 1) % pc->capacity;
    pc->count++;
    if (pc->count > pc->capacity) pc->bound_violations++;
    if (pc->count > pc->max_occupancy) pc->max_occupancy = pc->count;
    if (is_item) pc->produced++;
    pthread_mutex_unlock(&pc->lock);
    sem_post(&pc->full);
}

static void *pc_producer(void *arg)
{
    PCArg *a = arg;
    int seq;
    for (seq = 0; seq < a->pc->per_producer; seq++)
        pc_put(a->pc, a->id * a->pc->per_producer + seq, 1);
    return 0;
}

static void *pc_consumer(void *arg)
{
    PCArg *a = arg;
    PC *pc = a->pc;
    int *last = malloc(sizeof(int) * (size_t)pc->producers);
    int i;
    if (!last) return 0;
    for (i = 0; i < pc->producers; i++) last[i] = -1;
    for (;;) {
        int v;
        sem_wait(&pc->full);
        pthread_mutex_lock(&pc->lock);
        v = pc->buf[pc->head];
        pc->head = (pc->head + 1) % pc->capacity;
        pc->count--;
        if (pc->count < 0) pc->bound_violations++;
        if (v >= 0) {
            int pid = v / pc->per_producer, seq = v % pc->per_producer;
            if (last[pid] >= seq) pc->order_violations++;
            last[pid] = seq;
            if (pc->seen[v] < 255) pc->seen[v]++;
            pc->consumed++;
        }
        pthread_mutex_unlock(&pc->lock);
        sem_post(&pc->empty);
        if (v < 0) break;                       /* poison pill: no more items */
    }
    free(last);
    return 0;
}

int sync_producer_consumer(int producers, int consumers, int items_per_producer,
                           int capacity, PCResult *out)
{
    PC pc;
    pthread_t prod[MAX_THREADS], cons[MAX_THREADS];
    PCArg parg[MAX_THREADS], carg[MAX_THREADS];
    long total, i, dup = 0, missing = 0;
    int started_p = 0, started_c = 0, rc = SYNC_OK, k;

    if (producers < 1 || producers > MAX_THREADS || consumers < 1 || consumers > MAX_THREADS ||
        items_per_producer < 1 || items_per_producer > 100000 || capacity < 1 || capacity > 1024)
        return SYNC_BAD_INPUT;
    total = (long)producers * items_per_producer;

    memset(&pc, 0, sizeof pc);
    pc.capacity = capacity;
    pc.per_producer = items_per_producer;
    pc.producers = producers;
    pc.buf = calloc((size_t)capacity, sizeof(int));
    pc.seen = calloc((size_t)total, 1);
    if (!pc.buf || !pc.seen) { free(pc.buf); free(pc.seen); return SYNC_SYS_ERROR; }
    pthread_mutex_init(&pc.lock, 0);
    sem_init(&pc.empty, 0, (unsigned)capacity);
    sem_init(&pc.full, 0, 0);

    for (k = 0; k < consumers; k++) {
        carg[k].pc = &pc; carg[k].id = k;
        if (pthread_create(&cons[k], 0, pc_consumer, &carg[k])) { rc = SYNC_SYS_ERROR; break; }
        started_c++;
    }
    if (rc == SYNC_OK) {
        for (k = 0; k < producers; k++) {
            parg[k].pc = &pc; parg[k].id = k;
            if (pthread_create(&prod[k], 0, pc_producer, &parg[k])) { rc = SYNC_SYS_ERROR; break; }
            started_p++;
        }
    }
    for (k = 0; k < started_p; k++) pthread_join(prod[k], 0);
    for (k = 0; k < started_c; k++) pc_put(&pc, -1, 0);       /* one poison pill per consumer */
    for (k = 0; k < started_c; k++) pthread_join(cons[k], 0);

    for (i = 0; i < total; i++) {
        if (pc.seen[i] == 0) missing++;
        else if (pc.seen[i] > 1) dup += pc.seen[i] - 1;
    }
    memset(out, 0, sizeof *out);
    out->producers = producers; out->consumers = consumers;
    out->items_per_producer = items_per_producer; out->capacity = capacity;
    out->produced = pc.produced; out->consumed = pc.consumed;
    out->max_occupancy = pc.max_occupancy;
    out->duplicates = dup; out->missing = missing;
    out->order_violations = pc.order_violations;
    out->bound_violations = pc.bound_violations;
    out->ok = rc == SYNC_OK && pc.produced == total && pc.consumed == total && !dup && !missing &&
              !pc.order_violations && !pc.bound_violations && pc.count == 0;

    sem_destroy(&pc.empty); sem_destroy(&pc.full); pthread_mutex_destroy(&pc.lock);
    free(pc.buf); free(pc.seen);
    return rc;
}

/* ---------------------------------------------------------------- */
/* Dining philosophers                                               */
/* ---------------------------------------------------------------- */

#define DEADLOCK_TIMEOUT_MS 250

typedef struct {
    int n, meals, ordered;
    pthread_mutex_t fork[PHIL_MAX];
    pthread_barrier_t all_hold_left, all_gave_up;
    int meals_eaten[PHIL_MAX];
    int stuck[PHIL_MAX];
} Table;

typedef struct { Table *t; int id; } PhilArg;

static struct timespec deadline_in_ms(int ms)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += ms / 1000;
    ts.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
    return ts;
}

static void *philosopher(void *arg)
{
    PhilArg *a = arg;
    Table *t = a->t;
    int left = a->id, right = (a->id + 1) % t->n, m;

    if (!t->ordered) {
        /* Everyone grabs the left fork and waits until all of them hold one:
         * a circular wait is now guaranteed. Timed locks detect it instead of hanging. */
        struct timespec d;
        pthread_mutex_lock(&t->fork[left]);
        pthread_barrier_wait(&t->all_hold_left);
        d = deadline_in_ms(DEADLOCK_TIMEOUT_MS);
        if (pthread_mutex_timedlock(&t->fork[right], &d) == 0) {
            t->meals_eaten[a->id]++;                 /* cannot happen: neighbours hold it */
            pthread_mutex_unlock(&t->fork[right]);
        } else {
            t->stuck[a->id] = 1;
        }
        /* Nobody releases a fork until every philosopher has timed out, so the
         * outcome is deterministic: all stuck, or all fed. */
        pthread_barrier_wait(&t->all_gave_up);
        pthread_mutex_unlock(&t->fork[left]);
        return 0;
    }

    /* Ordered: always take the lower-numbered fork first, which breaks the cycle. */
    {
        int first = left < right ? left : right, second = left < right ? right : left;
        for (m = 0; m < t->meals; m++) {
            pthread_mutex_lock(&t->fork[first]);
            pthread_mutex_lock(&t->fork[second]);
            t->meals_eaten[a->id]++;
            sched_yield();                           /* "eating" */
            pthread_mutex_unlock(&t->fork[second]);
            pthread_mutex_unlock(&t->fork[first]);
        }
    }
    return 0;
}

int sync_philosophers(int n, int meals_each, int ordered, PhilResult *out)
{
    Table t;
    pthread_t th[PHIL_MAX];
    PhilArg arg[PHIL_MAX];
    int i, started = 0, rc = SYNC_OK, stuck = 0;

    if (n < 2 || n > PHIL_MAX || meals_each < 1 || meals_each > 100000) return SYNC_BAD_INPUT;
    memset(&t, 0, sizeof t);
    t.n = n; t.meals = meals_each; t.ordered = ordered ? 1 : 0;
    for (i = 0; i < n; i++) pthread_mutex_init(&t.fork[i], 0);
    pthread_barrier_init(&t.all_hold_left, 0, (unsigned)n);
    pthread_barrier_init(&t.all_gave_up, 0, (unsigned)n);

    for (i = 0; i < n; i++) {
        arg[i].t = &t; arg[i].id = i;
        if (pthread_create(&th[i], 0, philosopher, &arg[i])) { rc = SYNC_SYS_ERROR; break; }
        started++;
    }
    if (rc != SYNC_OK && !t.ordered) {
        /* Barriers expect all n threads; a partial start would hang, so stop here. */
        for (i = 0; i < started; i++) pthread_cancel(th[i]);
    }
    for (i = 0; i < started; i++) pthread_join(th[i], 0);

    memset(out, 0, sizeof *out);
    out->n = n; out->ordered = t.ordered; out->meals_each = meals_each;
    for (i = 0; i < n; i++) {
        out->meals[i] = t.meals_eaten[i];
        out->stuck[i] = t.stuck[i];
        stuck += t.stuck[i];
    }
    out->deadlocked = (stuck == n);

    for (i = 0; i < n; i++) pthread_mutex_destroy(&t.fork[i]);
    pthread_barrier_destroy(&t.all_hold_left);
    pthread_barrier_destroy(&t.all_gave_up);
    return rc;
}
