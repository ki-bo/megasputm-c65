/* Level 2 of the resource heap on the C65: see res_cache.h.
 *
 * The cache is a ring of 256-byte pages in REC half 1 (472 KB, DMA only); an entry starts on a page. A new
 * entry that does not fit up to the end of the ring starts at its beginning; entries it overlaps are dropped.
 * The REC places come from the memory map file (res_cache.s).
 */

#include "res_cache.h"
#include "dma.h"
#include "map.h"
#include "util.h"
#include <stdint.h>

#pragma clang section text="code_diskio" rodata="cdata_diskio" data="data_diskio" bss="bss_diskio"

#define CACHE_ENTRIES 128
#define CACHE_PAGES 1888      // 472 KB, the block rec_heap_level2 (c65-sputm.scm)
#define ENTRY_FREE 0xff

// res_cache.s: the DMA addresses of the heap level 1 and 2 blocks (bits 16-23)
extern const uint8_t res_cache_bank, res_heap_bank;
#define HEAP_FLAT_BASE 0x18000UL

static uint8_t entry_type[CACHE_ENTRIES];
static uint8_t entry_id[CACHE_ENTRIES];
static uint16_t entry_page[CACHE_ENTRIES];
static uint16_t entry_size[CACHE_ENTRIES];

static uint16_t ring_page;
static uint8_t victim;
static uint8_t found_entry;
static uint8_t open_entry;
static uint16_t open_fill;

#pragma clang section bss="zdata"
static uint8_t dma_list[12];                      // bank 0 chip RAM
#pragma clang section bss="bss_diskio"


void res_cache_init(void)
{
  for (uint8_t i = 0; i < CACHE_ENTRIES; ++i) {
    entry_type[i] = ENTRY_FREE;
  }
  ring_page = 0;
  victim = 0;
  open_entry = ENTRY_FREE;
}

uint16_t res_cache_find(uint8_t type, uint8_t id)
{
  for (uint8_t i = 0; i < CACHE_ENTRIES; ++i) {
    if (entry_type[i] == type && entry_id[i] == id) {
      found_entry = i;
      return entry_size[i];
    }
  }
  return 0;
}

void res_cache_read(uint32_t dest, uint16_t count)
{
  uint32_t src = (uint32_t)res_cache_bank << 16;
  src += (uint32_t)entry_page[found_entry] << 8;
  uint32_t dst = (uint32_t)res_heap_bank << 16;
  dst += dest - HEAP_FLAT_BASE;
  dma_copy_job(src, dst, count);
}

void res_cache_begin(uint8_t type, uint8_t id, uint16_t size)
{
  uint16_t pages = (size + 255) >> 8;
  if (size == 0xffff) {
    pages = 256;
  }
  if (ring_page + pages > CACHE_PAGES) {
    ring_page = 0;
  }

  // the entries the new one overwrites are dropped
  uint16_t end_page = ring_page + pages;
  uint8_t free_slot = ENTRY_FREE;
  for (uint8_t i = 0; i < CACHE_ENTRIES; ++i) {
    if (entry_type[i] != ENTRY_FREE) {
      uint16_t first = entry_page[i];
      uint16_t last = first + ((entry_size[i] + 255) >> 8);
      if (first < end_page && last > ring_page) {
        entry_type[i] = ENTRY_FREE;
      }
    }
    if (entry_type[i] == ENTRY_FREE && free_slot == ENTRY_FREE) {
      free_slot = i;
    }
  }
  if (free_slot == ENTRY_FREE) {
    free_slot = victim;
    ++victim;
    if (victim == CACHE_ENTRIES) {
      victim = 0;
    }
  }

  entry_type[free_slot] = type;
  entry_id[free_slot] = id;
  entry_page[free_slot] = ring_page;
  entry_size[free_slot] = size;
  open_entry = free_slot;
  open_fill = 0;
  ring_page = end_page;
}

void res_cache_append(uint8_t src_bank, uint16_t src_addr, uint16_t count)
{
  uint32_t src = (uint32_t)src_bank << 16;
  src += src_addr;
  uint32_t dst = (uint32_t)res_cache_bank << 16;
  dst += (uint32_t)entry_page[open_entry] << 8;
  dst += open_fill;
  dma_copy_job(src, dst, count);
  open_fill += count;
}

/**
  * @brief One DMA COPY of `count` bytes between 24 bit DMA addresses (chip RAM below $20000, the REC at $400000).
  */
void dma_copy_job(uint32_t src, uint32_t dst, uint16_t count)
{
  dma_list[0] = DMA_CMD_COPY;
  dma_list[1] = (uint8_t)count;
  dma_list[2] = (uint8_t)(count >> 8);
  dma_list[3] = (uint8_t)src;
  dma_list[4] = (uint8_t)(src >> 8);
  dma_list[5] = (uint8_t)(src >> 16);
  dma_list[6] = (uint8_t)dst;
  dma_list[7] = (uint8_t)(dst >> 8);
  dma_list[8] = (uint8_t)(dst >> 16);
  dma_list[9] = 0;
  dma_list[10] = 0;
  dma_list[11] = 0;
  dma_trigger(dma_list);
}
