/*
 * Tests for the real-threads module. Built three ways by the Makefile:
 * plain, with AddressSanitizer + UBSan, and with ThreadSanitizer (which would
 * report any data race in the synchronized code paths).
 */
#include "osight.h"
#include <stdio.h>
#include <string.h>

static int checks = 0, failures = 0;
#define CHECK(cond) do { checks++; if (!(cond)) { failures++; \
    printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

static void test_race(void)
{
    RaceResult r;
    int round;
    for (round = 0; round < 3; round++) {
        CHECK(sync_race(4, 20000, &r) == SYNC_OK);
        CHECK(r.expected == 80000);
        CHECK(r.safe_total == r.expected);          /* the mutex makes the total exact */
        CHECK(r.unsafe_total <= r.expected);        /* updates can only be lost, never invented */
        CHECK(r.unsafe_total > 0);
    }
    /* Not asserted: unsafe_total < expected. It is overwhelmingly likely but
     * timing-dependent, and a test must never be flaky. The demo prints it. */
    CHECK(sync_race(1, 10, &r) == SYNC_BAD_INPUT);
    CHECK(sync_race(4, 0, &r) == SYNC_BAD_INPUT);
    CHECK(sync_race(99, 10, &r) == SYNC_BAD_INPUT);
}

static void test_producer_consumer(void)
{
    static const int cfg[][4] = {           /* producers, consumers, items each, capacity */
        {1, 1, 500, 1},                     /* one slot: strict hand-off */
        {1, 1, 2000, 8},
        {4, 3, 1000, 5},
        {8, 8, 500, 1},                     /* heavy contention */
        {2, 6, 1500, 16},                   /* more consumers than producers */
        {6, 2, 1500, 3},                    /* more producers than consumers */
    };
    size_t i;
    int rep;
    for (rep = 0; rep < 3; rep++) {
        for (i = 0; i < sizeof cfg / sizeof cfg[0]; i++) {
            PCResult r;
            CHECK(sync_producer_consumer(cfg[i][0], cfg[i][1], cfg[i][2], cfg[i][3], &r) == SYNC_OK);
            CHECK(r.ok);
            CHECK(r.produced == (long)cfg[i][0] * cfg[i][2]);
            CHECK(r.consumed == r.produced);
            CHECK(r.duplicates == 0 && r.missing == 0);
            CHECK(r.order_violations == 0);
            CHECK(r.bound_violations == 0);
            CHECK(r.max_occupancy >= 1 && r.max_occupancy <= cfg[i][3]);
        }
    }
    {
        PCResult r;
        CHECK(sync_producer_consumer(0, 1, 10, 4, &r) == SYNC_BAD_INPUT);
        CHECK(sync_producer_consumer(1, 0, 10, 4, &r) == SYNC_BAD_INPUT);
        CHECK(sync_producer_consumer(1, 1, 0, 4, &r) == SYNC_BAD_INPUT);
        CHECK(sync_producer_consumer(1, 1, 10, 0, &r) == SYNC_BAD_INPUT);
        CHECK(sync_producer_consumer(99, 1, 10, 4, &r) == SYNC_BAD_INPUT);
    }
}

static void test_philosophers(void)
{
    PhilResult r;
    int n, i, rep;
    for (n = 2; n <= 7; n++) {
        CHECK(sync_philosophers(n, 3, 0, &r) == SYNC_OK);       /* naive: circular wait */
        CHECK(r.deadlocked == 1);
        for (i = 0; i < n; i++) CHECK(r.stuck[i] == 1 && r.meals[i] == 0);
    }
    for (rep = 0; rep < 3; rep++) {
        for (n = 2; n <= 8; n++) {
            CHECK(sync_philosophers(n, 200, 1, &r) == SYNC_OK); /* ordered: nobody starves */
            CHECK(r.deadlocked == 0);
            for (i = 0; i < n; i++) CHECK(r.meals[i] == 200 && r.stuck[i] == 0);
        }
    }
    CHECK(sync_philosophers(1, 3, 1, &r) == SYNC_BAD_INPUT);
    CHECK(sync_philosophers(5, 0, 1, &r) == SYNC_BAD_INPUT);
    CHECK(sync_philosophers(99, 3, 1, &r) == SYNC_BAD_INPUT);
}

int main(void)
{
    test_race();
    test_producer_consumer();
    test_philosophers();
    printf("sync: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
