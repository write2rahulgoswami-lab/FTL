/* flash_sim.h - Minimal NAND flash simulator.
 *
 * NAND rules this models (the ones that make an FTL necessary):
 *   1. Read/write happen at PAGE granularity.
 *   2. A page can only be written when it is ERASED (1 -> 0 transitions only).
 *      You cannot overwrite a page in place; you must erase first.
 *   3. Erase happens at BLOCK granularity (a block = many pages).
 *   4. Erases wear the block out, so we count them (for wear leveling).
 */
#ifndef FLASH_SIM_H
#define FLASH_SIM_H

#include <stdint.h>

#define PAGES_PER_BLOCK 4
#define NUM_BLOCKS      8
#define TOTAL_PAGES     (PAGES_PER_BLOCK * NUM_BLOCKS)
#define PAGE_SIZE       64          /* bytes of user data per page */

typedef enum { PAGE_FREE, PAGE_VALID, PAGE_INVALID } page_state_t;

typedef struct {
    uint8_t      data[PAGE_SIZE];
    page_state_t state;
} page_t;

typedef struct {
    page_t   pages[PAGES_PER_BLOCK];
    uint32_t erase_count;           /* wear indicator */
} block_t;

typedef struct {
    block_t blocks[NUM_BLOCKS];
} flash_t;

void flash_init(flash_t *f);

/* Physical page addressing: ppa = block * PAGES_PER_BLOCK + page. */
int  flash_read_page(flash_t *f, uint32_t ppa, uint8_t *buf);
int  flash_write_page(flash_t *f, uint32_t ppa, const uint8_t *buf); /* must be FREE */
int  flash_erase_block(flash_t *f, uint32_t block);

page_state_t flash_page_state(flash_t *f, uint32_t ppa);

#endif /* FLASH_SIM_H */
