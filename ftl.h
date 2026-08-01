/* ftl.h - Flash Translation Layer.
 *
 * The FTL hides NAND's "no in-place overwrite" rule from the user. The user
 * just does ftl_write(lba, data) / ftl_read(lba, data) like a normal disk.
 *
 * How it works:
 *   - Page-mapped L2P: a table maps each Logical Block Address (LBA) to a
 *     Physical Page Address (PPA).
 *   - Log-structured writes: every write goes to the next free page and the
 *     old page is marked INVALID (garbage). This is "out-of-place update".
 *   - Garbage collection: when free space runs low, pick the block with the
 *     most invalid pages, copy its still-valid pages elsewhere, erase it.
 *   - Wear leveling: GC prefers erasing the least-worn block among candidates
 *     so erases spread evenly and no block dies early.
 */
#ifndef FTL_H
#define FTL_H

#include "flash_sim.h"

#define NUM_LBAS TOTAL_PAGES        /* expose all pages as logical space */
#define PPA_NONE 0xFFFFFFFFu

typedef struct {
    flash_t  flash;
    uint32_t l2p[NUM_LBAS];         /* LBA -> PPA, or PPA_NONE if never written */
    uint32_t gc_count;              /* stats: how many GC passes ran */
    uint32_t valid_copies;          /* stats: pages relocated by GC */
} ftl_t;

void ftl_init(ftl_t *ftl);
int  ftl_write(ftl_t *ftl, uint32_t lba, const uint8_t *buf);
int  ftl_read(ftl_t *ftl, uint32_t lba, uint8_t *buf);
void ftl_print_stats(ftl_t *ftl);

#endif /* FTL_H */
