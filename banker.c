/*
 * Banker's algorithm: safety check and resource-request handling.
 */
#include "osight.h"
#include <string.h>

int bank_safe(const BankState *s, int *seq)
{
    int work[MAX_RES], finished[MAX_BANK_P] = {0};
    int count = 0, i, j, progress;

    memcpy(work, s->avail, sizeof(int) * MAX_RES);
    do {
        progress = 0;
        for (i = 0; i < s->n; i++) {
            int ok = 1;
            if (finished[i]) continue;
            for (j = 0; j < s->m; j++)
                if (s->max[i][j] - s->alloc[i][j] > work[j]) { ok = 0; break; }
            if (!ok) continue;
            for (j = 0; j < s->m; j++) work[j] += s->alloc[i][j];
            finished[i] = 1;
            if (seq) seq[count] = i;
            count++;
            progress = 1;
            break;                      /* restart the scan from process 0 */
        }
    } while (progress);
    return count == s->n;
}

int bank_request(BankState *s, int pid, const int *req)
{
    BankState trial;
    int j;

    if (pid < 0 || pid >= s->n) return BANK_BAD_INPUT;
    for (j = 0; j < s->m; j++)
        if (req[j] < 0) return BANK_BAD_INPUT;
    for (j = 0; j < s->m; j++)
        if (req[j] > s->max[pid][j] - s->alloc[pid][j]) return BANK_EXCEEDS_NEED;
    for (j = 0; j < s->m; j++)
        if (req[j] > s->avail[j]) return BANK_MUST_WAIT;

    trial = *s;
    for (j = 0; j < s->m; j++) {
        trial.avail[j] -= req[j];
        trial.alloc[pid][j] += req[j];
    }
    if (!bank_safe(&trial, 0)) return BANK_UNSAFE;
    *s = trial;
    return BANK_GRANTED;
}
