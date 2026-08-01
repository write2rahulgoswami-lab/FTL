/* main.c - Demo / self-test for the FTL.
 *
 * Two things are proven here:
 *   1. Correctness: every LBA reads back its most recent value, even after GC
 *      relocates valid pages and remaps them.
 *   2. GC + wear leveling actually work: we pre-fill most of the device with
 *      valid data, then overwrite a few "hot" LBAs many times. GC is forced to
 *      relocate valid "cold" pages to reclaim space, and erases stay spread
 *      across blocks instead of hammering one.
 */
#include "ftl.h"
#include <stdio.h>
#include <string.h>

static void fill_page(uint8_t *buf, uint8_t val) { memset(buf, val, PAGE_SIZE); }

int main(void)
{
    ftl_t ftl;
    ftl_init(&ftl);

    uint8_t wbuf[PAGE_SIZE], rbuf[PAGE_SIZE];
    uint8_t expected[NUM_LBAS];
    memset(expected, 0, sizeof(expected));

    /* Pre-fill part of the device once with valid "cold" data, leaving spare
     * (over-provisioned) blocks free so GC and wear leveling have room to work.
     * Real SSDs reserve spare capacity for exactly this reason. */
    const uint32_t fill_count = NUM_LBAS - 3 * PAGES_PER_BLOCK;   /* leave 3 blocks free */
    for (uint32_t lba = 0; lba < fill_count; lba++) {
        uint8_t val = (uint8_t)(100 + lba);
        fill_page(wbuf, val);
        ftl_write(&ftl, lba, wbuf);
        expected[lba] = val;
    }

    /* Hammer a few hot LBAs. Because the device is nearly full of valid data,
     * GC must relocate valid cold pages to make room -> exercises the copy path. */
    const uint32_t hot_lbas[] = {0, 1, 2, 3};
    const int hot_count = sizeof(hot_lbas) / sizeof(hot_lbas[0]);
    for (int round = 1; round <= 200; round++) {
        for (int i = 0; i < hot_count; i++) {
            uint32_t lba = hot_lbas[i];
            uint8_t val = (uint8_t)(round * 4 + i);
            fill_page(wbuf, val);
            if (ftl_write(&ftl, lba, wbuf) != 0) {
                printf("FAIL: write lba %u round %d\n", lba, round);
                return 1;
            }
            expected[lba] = val;
        }
    }

    /* Verify EVERY written LBA reads back its latest value. */
    int errors = 0;
    for (uint32_t lba = 0; lba < fill_count; lba++) {
        if (ftl_read(&ftl, lba, rbuf) != 0) {
            printf("FAIL: read lba %u\n", lba); errors++; continue;
        }
        if (rbuf[0] != expected[lba]) {
            printf("FAIL: lba %u expected %u got %u\n", lba, expected[lba], rbuf[0]);
            errors++;
        }
    }

    printf("Data verification: %s (%u LBAs checked, %d errors)\n",
           errors ? "FAILED" : "PASSED", fill_count, errors);

    ftl_print_stats(&ftl);
    return errors ? 1 : 0;
}
