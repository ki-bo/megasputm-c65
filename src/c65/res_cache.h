/* Level 2 of the resource heap on the C65: a resource cache in the REC, keyed by type and id,
 * in place of MEGASPUTM's disk sector cache in attic RAM. Every resource that diskio.c reads from the disk is also
 * stored here (a ring: new entries overwrite old ones, which are dropped); a resource found here is one copy.
 * Platform-neutral but for the two copy calls (res_cache_copy_to, res_cache_copy_from, res_cache.s).
 */

#pragma once

#include <stdint.h>

// code_diskio functions
void res_cache_init(void);

/**
  * @brief Looks a resource up.
  *
  * @return The size of its chunk (as diskio_start_resource_loading returns it), 0 if it is not in the cache. A
  *         found resource is the one res_cache_read copies.
  */
uint16_t res_cache_find(uint8_t type, uint8_t id);

/** @brief Copies the data of the found resource (the chunk behind its two size bytes) to the heap address `dest`. */
void res_cache_read(uint32_t dest, uint16_t count);

/** @brief Starts an entry of `size` bytes (chunk size, two size bytes included); res_cache_append fills it. */
void res_cache_begin(uint8_t type, uint8_t id, uint16_t size);

/** @brief Adds `count` bytes from the DMA address `src_bank`, `src_addr` (chip RAM or heap) to the entry res_cache_begin started. */
void res_cache_append(uint8_t src_bank, uint16_t src_addr, uint16_t count);

/**
  * @brief One DMA COPY of `count` bytes between 24 bit DMA addresses (chip RAM below $20000, the REC at $400000).
  *
  * No far pointer translation: the code banks at chip $18000 and up are loaded by it (diskio_load_file).
  */
void dma_copy_job(uint32_t src, uint32_t dst, uint16_t count);
