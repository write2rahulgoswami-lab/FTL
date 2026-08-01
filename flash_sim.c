/* flash_sim.c - Minimal NAND flash simulator. See flash_sim.h for the rules. */
#include "flash_sim.h"
#include <string.h>
#include <stdio.h>

void flash_init(flash_t *f)
{
    memset(f, 0, sizeof(*f));
    /* memset leaves every page in PAGE_FREE (== 0) and erase_count 0. */
}

static int ppa_ok(uint32_t ppa) { return ppa < TOTAL_PAGES; }

page_state_t flash_page_state(flash_t *f, uint32_t ppa)
{
    return f->blocks[ppa / PAGES_PER_BLOCK].pages[ppa % PAGES_PER_BLOCK].state;
}

int flash_read_page(flash_t *f, uint32_t ppa, uint8_t *buf)
{
    if (!ppa_ok(ppa)) return -1;
    page_t *p = &f->blocks[ppa / PAGES_PER_BLOCK].pages[ppa % PAGES_PER_BLOCK];
    if (p->state == PAGE_FREE) return -1;   /* nothing written here */
    memcpy(buf, p->data, PAGE_SIZE);
    return 0;
}

int flash_write_page(flash_t *f, uint32_t ppa, const uint8_t *buf)
{
    if (!ppa_ok(ppa)) return -1;
    page_t *p = &f->blocks[ppa / PAGES_PER_BLOCK].pages[ppa % PAGES_PER_BLOCK];
    if (p->state != PAGE_FREE) {
        /* The core NAND constraint: cannot overwrite without erase first. */
        fprintf(stderr, "flash: write to non-free page %u rejected\n", ppa);
        return -1;
    }
    memcpy(p->data, buf, PAGE_SIZE);
    p->state = PAGE_VALID;
    return 0;
}

int flash_erase_block(flash_t *f, uint32_t block)
{
    if (block >= NUM_BLOCKS) return -1;
    block_t *b = &f->blocks[block];
    for (int i = 0; i < PAGES_PER_BLOCK; i++)
        b->pages[i].state = PAGE_FREE;
    b->erase_count++;
    return 0;
}
