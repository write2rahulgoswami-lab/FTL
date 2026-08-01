/* ftl.c - Flash Translation Layer implementation. See ftl.h for the design. */
#include "ftl.h"
#include <string.h>
#include <stdio.h>

/* Keep one block's worth of pages in reserve so GC always has somewhere to
 * copy valid pages into before it erases the victim. */
#define GC_TRIGGER_FREE PAGES_PER_BLOCK

void ftl_init(ftl_t *ftl)
{
    flash_init(&ftl->flash);
    for (uint32_t i = 0; i < NUM_LBAS; i++)
        ftl->l2p[i] = PPA_NONE;
    ftl->gc_count     = 0;
    ftl->valid_copies = 0;
}

static uint32_t count_free(flash_t *f)
{
    uint32_t n = 0;
    for (uint32_t ppa = 0; ppa < TOTAL_PAGES; ppa++)
        if (flash_page_state(f, ppa) == PAGE_FREE) n++;
    return n;
}

/* Pick a FREE physical page to write to.
 *
 * Dynamic wear leveling: choose a free page inside the LEAST-erased block.
 * If we instead just grabbed the next sequential free page, the block we
 * erased most recently would keep getting reused and wear out first. Steering
 * writes toward low-erase blocks spreads wear evenly across the device.
 * Returns PPA_NONE if the device is genuinely full. */
static uint32_t find_free_ppa(ftl_t *ftl)
{
    flash_t *f = &ftl->flash;
    uint32_t best_ppa = PPA_NONE;
    uint32_t best_erase = 0;
    for (uint32_t blk = 0; blk < NUM_BLOCKS; blk++) {
        for (uint32_t i = 0; i < PAGES_PER_BLOCK; i++) {
            uint32_t ppa = blk * PAGES_PER_BLOCK + i;
            if (flash_page_state(f, ppa) != PAGE_FREE) continue;
            if (best_ppa == PPA_NONE || f->blocks[blk].erase_count < best_erase) {
                best_ppa = ppa;
                best_erase = f->blocks[blk].erase_count;
            }
            break;  /* one free page from this block is enough to consider it */
        }
    }
    return best_ppa;
}

static uint32_t block_invalid_pages(flash_t *f, uint32_t blk)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < PAGES_PER_BLOCK; i++)
        if (f->blocks[blk].pages[i].state == PAGE_INVALID) n++;
    return n;
}

/* Pick the GC victim: the block with the most garbage (invalid) pages.
 * Wear leveling tie-break: among equally-garbage blocks, erase the one that
 * has been erased the FEWEST times, so wear stays even across the device. */
static int pick_victim(flash_t *f)
{
    int victim = -1;
    uint32_t best_invalid = 0;
    for (uint32_t blk = 0; blk < NUM_BLOCKS; blk++) {
        uint32_t inv = block_invalid_pages(f, blk);
        if (inv == 0) continue;                 /* nothing to reclaim */
        if (inv > best_invalid ||
            (inv == best_invalid && victim >= 0 &&
             f->blocks[blk].erase_count < f->blocks[victim].erase_count)) {
            best_invalid = inv;
            victim = (int)blk;
        }
    }
    return victim;
}

/* Reclaim space: relocate the victim block's valid pages, then erase it. */
static int garbage_collect(ftl_t *ftl)
{
    flash_t *f = &ftl->flash;
    int victim = pick_victim(f);
    if (victim < 0) return -1;                  /* no garbage to collect */

    for (uint32_t i = 0; i < PAGES_PER_BLOCK; i++) {
        uint32_t ppa = victim * PAGES_PER_BLOCK + i;
        if (f->blocks[victim].pages[i].state != PAGE_VALID) continue;

        /* Find which LBA points here so we can fix the mapping after moving. */
        uint32_t lba = PPA_NONE;
        for (uint32_t l = 0; l < NUM_LBAS; l++)
            if (ftl->l2p[l] == ppa) { lba = l; break; }

        uint8_t tmp[PAGE_SIZE];
        flash_read_page(f, ppa, tmp);

        /* Copy to a free page OUTSIDE the victim block. */
        uint32_t dst = PPA_NONE;
        for (uint32_t j = 0; j < TOTAL_PAGES; j++) {
            if (j / PAGES_PER_BLOCK == (uint32_t)victim) continue;
            if (flash_page_state(f, j) == PAGE_FREE) { dst = j; break; }
        }
        if (dst == PPA_NONE) return -1;         /* should not happen with reserve */

        flash_write_page(f, dst, tmp);
        if (lba != PPA_NONE) ftl->l2p[lba] = dst;
        ftl->valid_copies++;
    }

    flash_erase_block(f, victim);
    ftl->gc_count++;
    return 0;
}

/* Allocate a free page, preferring the MOST-worn block (optionally excluding
 * one block). Used by static wear leveling to park cold data on already-worn
 * cells, freeing the fresh cells it vacated for future hot writes. */
static uint32_t alloc_free_prefer_worn(flash_t *f, int exclude_blk)
{
    uint32_t best = PPA_NONE, best_erase = 0;
    for (uint32_t blk = 0; blk < NUM_BLOCKS; blk++) {
        if ((int)blk == exclude_blk) continue;
        for (uint32_t i = 0; i < PAGES_PER_BLOCK; i++) {
            uint32_t ppa = blk * PAGES_PER_BLOCK + i;
            if (flash_page_state(f, ppa) != PAGE_FREE) continue;
            if (best == PPA_NONE || f->blocks[blk].erase_count > best_erase) {
                best = ppa; best_erase = f->blocks[blk].erase_count;
            }
            break;
        }
    }
    return best;
}

/* Static wear leveling. Dynamic leveling only spreads wear across blocks that
 * are actively rewritten; a block full of cold (never-updated) data would sit
 * at a low erase count forever while hot blocks wear out. When the gap between
 * the most- and least-worn block grows too large, we forcibly evacuate the
 * coldest occupied block so it can re-enter the wear rotation. */
#define WEAR_GAP_THRESHOLD 4

static void static_wear_level(ftl_t *ftl)
{
    flash_t *f = &ftl->flash;

    uint32_t max_erase = 0;
    int cold_blk = -1;
    for (uint32_t blk = 0; blk < NUM_BLOCKS; blk++) {
        if (f->blocks[blk].erase_count > max_erase)
            max_erase = f->blocks[blk].erase_count;
        /* coldest block that actually holds valid data */
        int has_valid = 0;
        for (uint32_t i = 0; i < PAGES_PER_BLOCK; i++)
            if (f->blocks[blk].pages[i].state == PAGE_VALID) { has_valid = 1; break; }
        if (has_valid &&
            (cold_blk < 0 ||
             f->blocks[blk].erase_count < f->blocks[cold_blk].erase_count))
            cold_blk = (int)blk;
    }
    if (cold_blk < 0) return;
    if (max_erase - f->blocks[cold_blk].erase_count < WEAR_GAP_THRESHOLD) return;

    /* Evacuate the cold block's valid pages onto worn cells, then erase it. */
    for (uint32_t i = 0; i < PAGES_PER_BLOCK; i++) {
        uint32_t ppa = cold_blk * PAGES_PER_BLOCK + i;
        if (f->blocks[cold_blk].pages[i].state != PAGE_VALID) continue;

        uint32_t lba = PPA_NONE;
        for (uint32_t l = 0; l < NUM_LBAS; l++)
            if (ftl->l2p[l] == ppa) { lba = l; break; }

        uint8_t tmp[PAGE_SIZE];
        flash_read_page(f, ppa, tmp);
        uint32_t dst = alloc_free_prefer_worn(f, cold_blk);
        if (dst == PPA_NONE) return;            /* no room; skip this pass */
        flash_write_page(f, dst, tmp);
        if (lba != PPA_NONE) ftl->l2p[lba] = dst;
        ftl->valid_copies++;
    }
    flash_erase_block(f, cold_blk);
    ftl->gc_count++;
}

int ftl_write(ftl_t *ftl, uint32_t lba, const uint8_t *buf)
{
    if (lba >= NUM_LBAS) return -1;

    if (count_free(&ftl->flash) <= GC_TRIGGER_FREE) {
        if (garbage_collect(ftl) != 0 && count_free(&ftl->flash) == 0)
            return -1;                          /* truly full */
        static_wear_level(ftl);                 /* keep wear even across blocks */
    }

    uint32_t new_ppa = find_free_ppa(ftl);
    if (new_ppa == PPA_NONE) return -1;

    if (flash_write_page(&ftl->flash, new_ppa, buf) != 0) return -1;

    /* Out-of-place update: retire the old physical page as garbage. */
    uint32_t old_ppa = ftl->l2p[lba];
    if (old_ppa != PPA_NONE)
        ftl->flash.blocks[old_ppa / PAGES_PER_BLOCK]
            .pages[old_ppa % PAGES_PER_BLOCK].state = PAGE_INVALID;

    ftl->l2p[lba] = new_ppa;
    return 0;
}

int ftl_read(ftl_t *ftl, uint32_t lba, uint8_t *buf)
{
    if (lba >= NUM_LBAS) return -1;
    uint32_t ppa = ftl->l2p[lba];
    if (ppa == PPA_NONE) return -1;             /* never written */
    return flash_read_page(&ftl->flash, ppa, buf);
}

void ftl_print_stats(ftl_t *ftl)
{
    printf("\n--- FTL stats ---\n");
    printf("GC passes run   : %u\n", ftl->gc_count);
    printf("Valid pages moved by GC: %u\n", ftl->valid_copies);
    printf("Free pages left : %u / %u\n", count_free(&ftl->flash), TOTAL_PAGES);
    printf("Per-block erase counts (wear):\n");
    for (uint32_t b = 0; b < NUM_BLOCKS; b++)
        printf("  block %u: %u erases\n", b, ftl->flash.blocks[b].erase_count);
}
