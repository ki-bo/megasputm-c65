/* MEGASPUTM on the C65: the cel decoder's side of the actor unit: the caches of
 * cels and poses.
 *
 * The cel cache: a cel is decoded when gfx_actor.c asks for it and it is not there (cel.s: the runs into the work area;
 * here: the RLE from the heap into cel_stage, the work area cleared, the planes gathered, the mask = OR of the planes).
 * Key: costume, cel offset, mirrored, colour table. A ring of 12 KB in the actor scratch bank ($a000-$cfff, the scratch
 * planes of gfx_actor.c are below); an entry the ring overwrites is dropped.
 *
 * The pose cache: the composed poses, kept by what they show (pose_get), so an actor finds the poses of its last steps
 * and those of another actor with the same costume. A ring of 30 KB in the decode bank from $6000 (POSE_BASE), above the
 * work area of the decoders. gfx_actor.c composes, stores and draws them; here is only the directory.
 *
 * Code section: code_actor2 (the bank at $1a000, called through map.s cel_get_far); it sees no data of the other bank.
 */
#include "actor.h"
#include "c65/gfx_c65.h"
#include <stdint.h>

#define CACHE_BASE     0xa000U
#define CACHE_SIZE     0x3000U
#define NENT           40            // cel cache entries
#define NONE           0xff
#define CEL_END_PAGE   0xe0          // cel.s: rows of a cel in the pages below it
#define STAGE_SIZE     512           // cel.s cel_stage

#define DMA_MIX        0x01
#define DMA_FILL       0x03
#define MIN_OR         0xe0          // destination OR source

extern const uint8_t cel_bank_heap, cel_bank_work, cel_bank_scratch;
// cel.s
extern uint8_t cel_stage[STAGE_SIZE];
extern uint8_t cel_width, cel_height, cel_row_bytes, cel_mirror, cel_table, cel_black_used;
void cel_decode(void);
extern void dma_run_whole(void *dma_list);
// zdata, shared with gfx_actor.c
extern uint8_t actor_list[12];
extern uint8_t canvas_costume, canvas_table;

#pragma clang section text="code_actor2" rodata="cdata_actor2" data="data_actor2" bss="bss_actor2"

static uint8_t ent_costume[NENT];            // 0 = free
static uint16_t ent_offset[NENT];            // cel offset in the costume
static uint8_t ent_flags[NENT];              // bit 7 mirrored, bits 3-0 colour table id (0 default, else palette)
static uint16_t ent_addr[NENT];              // plane 0 in the scratch bank
static uint16_t ent_size[NENT];              // 5 planes
static uint16_t ring_next;                   // next free byte of the ring, an offset from CACHE_BASE
static uint8_t ent_next;                     // the entry taken next (the oldest)
// the poses: the whole key is kept and compared; pose_sum only finds the entry fast
static uint8_t pose_sum[POSES];
static uint8_t pose_costume[POSES];
static uint8_t pose_flags[POSES];            // bit 7: the actor looks left (mirrored), bits 3-0 the colour table as in ent_flags
static uint8_t pose_width[POSES];            // the box in pixels
static uint8_t pose_height[POSES];           // 0: a free entry
static uint8_t pose_commands[POSES * CEL_LEVELS];   // the animation command of each cel level
static uint16_t pose_start[POSES];           // offsets from POSE_BASE
static uint16_t pose_end[POSES];
static uint16_t pose_ring;                   // next free byte of the ring
static uint8_t pose_next;                    // the entry taken next (the oldest)

/** 128 / S: rows of a job of at most 128 bytes. */
static const uint8_t rows_of_128[17] = { 0, 128, 64, 42, 32, 25, 21, 18, 16, 14, 12, 11, 10, 9, 9, 8, 8 };

//-----------------------------------------------------------------------------------------------

/** One DMA job from the list built here, whole. count: bytes, or with modulo/XY rows << 8 | columns. */
static void dma_job(uint8_t command, uint16_t count, uint16_t src, uint8_t src_bank, uint16_t dst, uint8_t dst_bank,
                    uint8_t cmd_hi, uint16_t modulo)
{
  actor_list[0] = command;
  actor_list[1] = (uint8_t)count;
  actor_list[2] = (uint8_t)(count >> 8);
  actor_list[3] = (uint8_t)src;
  actor_list[4] = (uint8_t)(src >> 8);
  actor_list[5] = src_bank;
  actor_list[6] = (uint8_t)dst;
  actor_list[7] = (uint8_t)(dst >> 8);
  actor_list[8] = dst_bank;
  actor_list[9] = cmd_hi;
  actor_list[10] = (uint8_t)modulo;
  actor_list[11] = (uint8_t)(modulo >> 8);
  dma_run_whole(actor_list);
}

/** A plain one-byte COPY before the first FILL of a sequence: a FILL behind a job with a shifted XY side is shifted
 *  itself. A byte in the unused tail of scratch block 4. */
static void dma_unshift(void)
{
  dma_job(DMA_COPY, 1, 0x9ff0, cel_bank_scratch, 0x9ff0, cel_bank_scratch, 0, 0);
}

static uint8_t cache_find(uint8_t costume, uint16_t offset, uint8_t flags)
{
  for (uint8_t e = 0; e < NENT; ++e) {
    if (ent_costume[e] == costume && ent_offset[e] == offset && ent_flags[e] == flags) {
      return e;
    }
  }
  return NONE;
}

/** Room for `size` bytes in the ring: the entries it overwrites are dropped. Returns the entry slot. */
static uint8_t cache_alloc(uint16_t size, uint16_t *addr)
{
  uint16_t start;
  uint8_t slot;

  if (ring_next + size > CACHE_SIZE) {
    ring_next = 0;
  }
  start = ring_next;
  ring_next += size;
  uint16_t new_start = CACHE_BASE + start;
  uint16_t new_end = new_start + size;

  for (uint8_t e = 0; e < NENT; ++e) {
    if (ent_costume[e] == 0) {
      continue;
    }
    uint16_t old_start = ent_addr[e];
    uint16_t old_end = old_start + ent_size[e];

    if (old_start < new_end && old_end > new_start) {
      ent_costume[e] = 0;
    }
  }
  slot = ent_next;
  ++ent_next;
  if (ent_next == NENT) {
    ent_next = 0;
  }
  *addr = new_start;
  return slot;
}


/** Decodes a cel into the cache at `addr`: the RLE from the heap into cel_stage, the work
 *  area cleared, the runs drawn (cel.s), the planes gathered per plane by a modulo COPY, the mask = OR of the planes. */
static void cel_decode_into(uint8_t width, uint8_t height, uint16_t card, uint8_t mirror, uint16_t addr)
{
  uint8_t row_bytes = ((width + 7) >> 3) + 1;
  uint16_t plane_size = (uint16_t)row_bytes * height;
  uint8_t work_page = CEL_END_PAGE - height - 0x80;
  uint16_t work = (uint16_t)work_page << 8;                           // row 0 in the decode area
  uint8_t columns = row_bytes * 5;
  uint16_t stage = (uint16_t)cel_stage;
  uint8_t per;
  uint16_t step;                                                      // bytes of a full job in the cache

  dma_job(DMA_COPY, STAGE_SIZE, card, cel_bank_heap, stage, 0, 0, 0);
  cel_width = width;
  cel_height = height;
  cel_row_bytes = row_bytes;
  cel_mirror = mirror;
  cel_table = canvas_table;
  // the work area: 5 planes of S bytes in each of the row pages
  dma_unshift();
  per = (row_bytes <= 8) ? 8 : 4;
  dma_series_list.command = DMA_FILL;
  dma_series_list.count = columns;
  dma_series_list.src = 0;
  dma_series_list.src_bank = 0;
  dma_series_list.dst = work;
  dma_series_list.dst_bank = cel_bank_work;
  dma_series_list.command_hi = DMA_DST_MODULO;
  dma_series_list.modulo = 257 - columns;
  dma_series_rows = per;
  dma_series_step_src = 0;                                            // the fill byte stays
  dma_series_step_dst = (uint16_t)per << 8;
  dma_series_chunked(height);
  cel_decode();
  // planes 0-3: S bytes of each row page (source modulo 256), packed S x H
  per = rows_of_128[row_bytes];
  step = (uint16_t)per * row_bytes;
  dma_series_list.command = DMA_COPY;
  dma_series_list.count = row_bytes;
  dma_series_list.src_bank = cel_bank_work;
  dma_series_list.dst_bank = cel_bank_scratch;
  dma_series_list.command_hi = DMA_SRC_MODULO;
  dma_series_list.modulo = 257 - row_bytes;
  dma_series_rows = per;
  dma_series_step_src = (uint16_t)per << 8;
  dma_series_step_dst = step;
  uint16_t src = work;
  uint16_t dst = addr;

  for (uint8_t plane = 0; plane < 4; ++plane) {
    dma_series_list.src = src;
    dma_series_list.dst = dst;
    dma_series_chunked(height);
    src += row_bytes;
    dst += plane_size;
  }
  // the mask: plane 0, then OR planes 1-3 (colour 0 is transparent: the mask is the OR of the planes)
  uint16_t mask_addr = dst;

  dma_job(DMA_COPY, plane_size, addr, cel_bank_scratch, mask_addr, cel_bank_scratch, 0, 0);
  if (cel_black_used) {                      // opaque black: the 5th work plane
    dma_series_list.command = DMA_MIX;
    dma_series_list.command_hi = MIN_OR | DMA_SRC_MODULO;
    dma_series_list.src = src;
    dma_series_list.dst = mask_addr;
    dma_series_chunked(height);
  }
  dma_series_list.command = DMA_MIX;
  dma_series_list.src_bank = cel_bank_scratch;
  dma_series_list.command_hi = MIN_OR | DMA_SRC_MODULO | DMA_DST_MODULO;
  dma_series_list.modulo = 1;                // rows of S bytes without a gap: chunks by rows as the others
  dma_series_step_src = step;
  src = addr;
  for (uint8_t plane = 1; plane < 4; ++plane) {
    src += plane_size;
    dma_series_list.src = src;
    dma_series_list.dst = mask_addr;
    dma_series_chunked(height);
  }
}

/** The cache address of a cel of the costume being composed (canvas_costume, canvas_table): found, or decoded now (a miss).
 *  The result is cel_get_addr (the caller is in the other bank, map.s cel_get_far). */
void cel_get(uint8_t width, uint8_t height, uint16_t card, uint16_t offset, uint8_t mirror)
{
  uint8_t flags = mirror;
  uint8_t slot;
  uint16_t addr;

  if (cmap_custom[canvas_table]) {
    flags |= canvas_table + 1;
  }
  slot = cache_find(canvas_costume, offset, flags);
  if (slot == NONE) {
    uint8_t row_bytes = ((width + 7) >> 3) + 1;
    uint16_t size = (uint16_t)row_bytes * height * 5;

    slot = cache_alloc(size, &addr);
    cel_decode_into(width, height, card, mirror, addr);
    ent_costume[slot] = canvas_costume;
    ent_offset[slot] = offset;
    ent_flags[slot] = flags;
    ent_addr[slot] = addr;
    ent_size[slot] = size;
  }
  cel_get_addr = ent_addr[slot];
}

/** The place for a new pose of `size` bytes: the poses the ring overwrites there are dropped. Returns the entry; the caller
 *  fills in the key. The bytes of the dropped poses are still there: gfx_actor.c may draw them until it stores the new one. */
static uint8_t pose_reserve(uint16_t size)
{
  uint8_t entry = pose_next;
  uint16_t start = pose_ring;
  uint16_t end = start + size;

  if (end > POSE_SIZE) {
    start = 0;
    end = size;
  }
  for (uint8_t p = 0; p < POSES; ++p) {
    if (pose_start[p] < end && pose_end[p] > start) {
      pose_height[p] = 0;
    }
  }
  pose_start[entry] = start;
  pose_end[entry] = end;
  pose_ring = end;
  ++pose_next;
  if (pose_next == POSES) {
    pose_next = 0;
  }
  return entry;
}

/** The pose of an actor: found by what it shows, or a place for it (POSE_NEW: gfx_actor.c composes and stores it before it
 *  asks again). Key: costume, side, colour table, the box, and the command of every cel level; no other thing decides the
 *  pixels (a costume's data never change, also when it is loaded again). A table that was not changed counts as the default,
 *  for all actors. cel_get_addr is its address. */
uint8_t pose_get(uint8_t local_id, uint8_t width, uint8_t height)
{
  const uint8_t *commands = local_actors.cel_level_cmd_offs[local_id];
  uint8_t global_id = local_actors.global_id[local_id];
  uint8_t flags = 0;
  uint8_t sum;
  uint8_t *key;

  if (actors.dir[global_id] == FACING_LEFT) {
    flags = 0x80;
  }
  if (cmap_custom[canvas_table]) {
    flags |= canvas_table + 1;
  }
  sum = canvas_costume ^ flags;
  for (uint8_t level = 0; level < CEL_LEVELS; ++level) {
    uint8_t twice = sum + sum;                         // sum * 3: no level is shifted out

    sum += twice;
    sum += commands[level];
  }
  for (uint8_t p = 0; p < POSES; ++p) {
    if (pose_sum[p] != sum) {
      continue;
    }
    if (pose_height[p] != height || pose_width[p] != width || pose_costume[p] != canvas_costume || pose_flags[p] != flags) {
      continue;
    }
    uint16_t key_offset = (uint16_t)p * CEL_LEVELS;
    uint8_t level = 0;

    key = pose_commands + key_offset;
    while (level < CEL_LEVELS && key[level] == commands[level]) {
      ++level;
    }
    if (level == CEL_LEVELS) {
      cel_get_addr = POSE_BASE + pose_start[p];
      return p;
    }
  }
  uint8_t row_bytes = (uint8_t)(width + 7) >> 3;
  uint16_t plane_size = (uint16_t)row_bytes * height;
  uint8_t entry = pose_reserve(plane_size * 5);
  uint16_t key_offset = (uint16_t)entry * CEL_LEVELS;

  pose_sum[entry] = sum;
  pose_costume[entry] = canvas_costume;
  pose_flags[entry] = flags;
  pose_width[entry] = width;
  pose_height[entry] = height;
  key = pose_commands + key_offset;
  for (uint8_t level = 0; level < CEL_LEVELS; ++level) {
    key[level] = commands[level];
  }
  cel_get_addr = POSE_BASE + pose_start[entry];
  return entry | POSE_NEW;
}

/** Drops the cels and poses of the colour tables that changed (only that actor's) and clears
 *  cmap_changed; gfx_actor.c has let the actors go of these poses before. */
void cel_drop_tables(void)
{
  for (uint8_t table = 0; table < CMAP_TABLES; ++table) {
    uint16_t table_bit = (uint16_t)1 << table;
    uint8_t table_flag = table + 1;

    if (cmap_changed & table_bit) {
      for (uint8_t e = 0; e < NENT; ++e) {
        uint8_t flags = ent_flags[e] & 15;

        if (flags == table_flag) {
          ent_costume[e] = 0;
        }
      }
      for (uint8_t p = 0; p < POSES; ++p) {
        uint8_t flags = pose_flags[p] & 15;

        if (flags == table_flag) {
          pose_height[p] = 0;
        }
      }
    }
  }
  cmap_changed = 0;
}

