# Flash Translation Layer (FTL) — mini implementation in C

A small, self-contained FTL that makes raw NAND flash usable as a normal
block device. This is the same class of firmware logic that runs inside SSD
and HDD-cache controllers.

```
make run
```

Expected output: data verification **PASSED**, GC runs many times, and erase
counts stay roughly equal across all blocks (wear leveling working).

## The problem an FTL solves

NAND flash has three awkward rules:

1. Reads and writes happen per **page**.
2. A page **cannot be overwritten in place** — you can only write a page that
   is currently erased.
3. Erase happens per **block** (many pages) and slowly **wears the block out**.

So you cannot just do `write(address, data)` twice to the same spot. The FTL
hides all of this and gives the user a simple `read(lba)` / `write(lba)` API.

## How it works

| Concept | Where | One-line explanation |
|---|---|---|
| **L2P mapping** | `ftl.l2p[]` | Maps each Logical Block Address to a Physical Page Address. |
| **Out-of-place update** | `ftl_write()` | Every write goes to a fresh free page; the old page is marked garbage (INVALID). |
| **Garbage collection** | `garbage_collect()` | When free space is low, pick the block with the most garbage, relocate its still-valid pages, then erase it to reclaim space. |
| **Dynamic wear leveling** | `find_free_ppa()` | New writes are steered to the **least-worn** block so no block gets hammered. |
| **Static wear leveling** | `static_wear_level()` | Cold (never-updated) data is force-migrated off low-wear blocks so those blocks rejoin the wear rotation. |

## Files

- `flash_sim.[ch]` — a fake NAND chip that enforces the three rules above.
- `ftl.[ch]` — the translation layer (mapping, GC, wear leveling).
- `main.c` — a self-test: writes far more data than the device holds, then
  verifies every logical block still reads back its latest value.

## Interview talking points

- **Why can't you overwrite flash in place?** → 1→0 only; must erase (block
  granularity) first. This is *the* reason an FTL exists.
- **Write amplification.** GC copies valid pages before erasing, so one logical
  write can cause several physical writes. The `valid pages moved by GC` stat is
  exactly this. Over-provisioning (spare blocks) reduces it.
- **Dynamic vs static wear leveling.** Dynamic spreads *active* writes; static
  handles *cold* data that would otherwise pin a block at a low erase count
  forever. This project shows both — turn off `static_wear_level()` and the
  erase counts become badly skewed.
- **Page-mapped vs block-mapped FTL.** This is page-mapped (flexible, larger
  mapping table). Real drives often use a hybrid to shrink the table.
- **Trade-off knobs.** `GC_TRIGGER_FREE` (when to collect), `WEAR_GAP_THRESHOLD`
  (how aggressively to level wear), and over-provisioning amount.

## Possible extensions

- Power-loss recovery: persist the L2P table / rebuild it from page metadata.
- Bad-block management: retire blocks whose erase count hits the endurance limit.
- Hybrid (page + block) mapping to shrink the mapping table.
