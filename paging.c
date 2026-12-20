/*
 * Page replacement simulator: FIFO, LRU, Optimal (Belady's MIN) and Clock.
 */
#include "osight.h"
#include <string.h>

const char *const PAGE_ALGOS[] = {"fifo", "lru", "opt", "clock", 0};

const char *page_title(const char *algo)
{
    if (!strcmp(algo, "fifo"))  return "FIFO";
    if (!strcmp(algo, "lru"))   return "LRU (Least Recently Used)";
    if (!strcmp(algo, "opt"))   return "Optimal (farthest next use)";
    if (!strcmp(algo, "clock")) return "Clock (second chance)";
    return algo;
}

static int find(const int *frames, int nframes, int page)
{
    int i;
    for (i = 0; i < nframes; i++)
        if (frames[i] == page) return i;
    return -1;
}

int page_run(const char *algo, const int *ref, int nref, int nframes, PageResult *out)
{
    int frames[MAX_FRAMES], loaded[MAX_FRAMES], used[MAX_FRAMES], refbit[MAX_FRAMES];
    int hand = 0, i, j;
    int id = -1;

    if (!strcmp(algo, "fifo")) id = 0;
    else if (!strcmp(algo, "lru")) id = 1;
    else if (!strcmp(algo, "opt")) id = 2;
    else if (!strcmp(algo, "clock")) id = 3;
    if (id < 0) return PAGE_BAD_ALGO;
    if (nref < 1 || nref > MAX_REF || nframes < 1 || nframes > MAX_FRAMES) return PAGE_BAD_INPUT;
    for (i = 0; i < nref; i++)
        if (ref[i] < 0) return PAGE_BAD_INPUT;

    memset(out, 0, sizeof *out);
    out->algo = algo;
    out->nframes = nframes;
    out->nref = nref;
    for (i = 0; i < nframes; i++) { frames[i] = -1; loaded[i] = used[i] = refbit[i] = 0; }

    for (i = 0; i < nref; i++) {
        int page = ref[i], slot = find(frames, nframes, page);
        PageStep *s = &out->step[i];
        s->page = page;
        s->victim = -1;

        if (slot >= 0) {                       /* hit */
            used[slot] = i;
            refbit[slot] = 1;
            out->hits++;
        } else {                               /* fault */
            s->fault = 1;
            out->faults++;
            slot = find(frames, nframes, -1);  /* free frame first (all but clock) */
            if (id == 3) {
                while (refbit[hand]) { refbit[hand] = 0; hand = (hand + 1) % nframes; }
                slot = hand;
                hand = (hand + 1) % nframes;
            } else if (slot < 0) {
                if (id == 0) {                 /* oldest loaded page */
                    slot = 0;
                    for (j = 1; j < nframes; j++)
                        if (loaded[j] < loaded[slot]) slot = j;
                } else if (id == 1) {          /* least recently used */
                    slot = 0;
                    for (j = 1; j < nframes; j++)
                        if (used[j] < used[slot]) slot = j;
                } else {                       /* page whose next use is farthest away */
                    int far = -1;
                    for (j = 0; j < nframes; j++) {
                        int k, next = nref + 1;
                        for (k = i + 1; k < nref; k++)
                            if (ref[k] == frames[j]) { next = k; break; }
                        if (next > far) { far = next; slot = j; }
                    }
                }
            }
            s->victim = frames[slot];
            frames[slot] = page;
            loaded[slot] = i;
            used[slot] = i;
            refbit[slot] = 1;
        }
        memcpy(s->frames, frames, sizeof(int) * MAX_FRAMES);
        for (j = nframes; j < MAX_FRAMES; j++) s->frames[j] = -1;
    }
    out->fault_rate = (double)out->faults / nref;
    return PAGE_OK;
}
