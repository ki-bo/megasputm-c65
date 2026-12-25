/* Track buffer of the disk on the C65: see track_buffer.h.
 *
 * Eight slots of 5 KB in REC half 1 (DMA only), a slot holds the ten sectors of one side of a track. The
 * REC place comes from the memory map file (res_cache.s).
 */

#include "track_buffer.h"
#include "gfx_c65.h"
#include "save_disk_config.h"
#include "util.h"
#include <stdint.h>

#pragma clang section text="code_diskio" rodata="cdata_diskio" data="data_diskio" bss="bss_diskio"

#define SLOTS TRACK_SLOTS        // the last LENT_SLOTS of them go to save_disk.c (save_disk.s has the place)
#define SLOT_FREE 0xff
#define SECTORS_PER_SIDE 10
#define SLOT_PAGES 20             // 10 sectors of 512 bytes
#define SECTOR_SIZE 512
#define FDC_BUFFER_BANK 1         // the F011 sector buffer: chip RAM $10000

extern const uint16_t track_buffer_page;       // res_cache.s: DMA address bits 8-23
extern volatile uint8_t raster_irq_counter;    // irq.s: frames
extern void f011_start_sector(uint16_t location);
extern uint8_t f011_finish_sector(void);
extern uint8_t f011_read_sector(uint16_t location);

static uint8_t slots;              // in use: SLOTS, less while some are lent
static uint8_t slot_disk[SLOTS];
static uint8_t slot_side[SLOTS];   // track * 2 + side
static uint8_t slot_order[SLOTS];  // slot numbers, the one used last first

static uint8_t head_track;         // where the last read ended: track, sector of the side, frame
static uint8_t head_sector;
static uint8_t head_frame;

static uint8_t first_sector(uint8_t track);
static uint16_t sector_page(uint8_t slot, uint8_t sector);
static void copy_to_sector_buffer(uint16_t page);
static void copy_from_sector_buffer(uint16_t page);
static void run_copy(void);
static void use_slot(uint8_t position);

void track_buffer_init(void)
{
  for (uint8_t i = 0; i < SLOTS; ++i) {
    slot_disk[i] = SLOT_FREE;
    slot_order[i] = i;
  }
  slots = SLOTS;
}

void track_buffer_lend(void)
{
  track_buffer_init();
  slots = SLOTS - LENT_SLOTS;        // the order begins with the lower slots
}

uint8_t track_buffer_is_lent(void)
{
  return slots != SLOTS;
}

uint8_t track_buffer_get(uint8_t disk_num, uint8_t track, uint8_t sector)
{
  uint8_t disk_side = track * 2;
  if (sector >= SECTORS_PER_SIDE) {
    sector -= SECTORS_PER_SIDE;
    ++disk_side;
  }

  for (uint8_t i = 0; i < slots; ++i) {
    uint8_t slot = slot_order[i];
    if (slot_disk[slot] == disk_num && slot_side[slot] == disk_side) {
      use_slot(i);
      uint16_t page = sector_page(slot, sector);
      copy_to_sector_buffer(page);
      return 1;
    }
  }
  return 0;
}

uint8_t track_buffer_read(uint8_t disk_num, uint8_t track, uint8_t sector)
{
  uint8_t disk_side = track * 2;
  uint8_t side_start = 0;
  if (sector >= SECTORS_PER_SIDE) {
    side_start = SECTORS_PER_SIDE;
    ++disk_side;
  }

  // the slot not used for the longest time
  uint8_t slot = slot_order[slots - 1];
  slot_disk[slot] = SLOT_FREE;

  uint8_t status = 0;
  uint8_t current = first_sector(track);
  uint8_t previous = 0;
  for (uint8_t i = 0; i < SECTORS_PER_SIDE; ++i) {
    uint8_t physical_sector = side_start + current;
    uint16_t location = make16(physical_sector, track);
    f011_start_sector(location);
    if (i != 0) {
      // the sector before, copied while the F011 already waits for this one
      uint16_t page = sector_page(slot, previous);
      copy_from_sector_buffer(page);
    }
    status = f011_finish_sector();
    if (status != 0) {
      break;
    }
    previous = current;
    ++current;
    if (current == SECTORS_PER_SIDE) {
      current = 0;
    }
  }
  head_track = track;
  head_sector = previous;
  head_frame = raster_irq_counter;

  if (status != 0) {
    uint16_t location = make16(sector, track);
    return f011_read_sector(location);
  }

  uint16_t last_page = sector_page(slot, previous);
  copy_from_sector_buffer(last_page);
  slot_disk[slot] = disk_num;
  slot_side[slot] = disk_side;
  track_buffer_get(disk_num, track, sector);
  return 0;
}

/**
  * @brief The sector (0-9) that comes under the head next: the read of a side starts there.
  *
  * A sector passes in 20 ms, a frame. A seek takes 3 ms a track and 24 ms to settle. After a long time or a stop of the
  * motor the result is any sector, which is as good as another.
  */
static uint8_t first_sector(uint8_t track)
{
  uint8_t frames = raster_irq_counter - head_frame;
  uint8_t steps = track - head_track;
  if (track < head_track) {
    steps = head_track - track;
  }
  if (steps != 0) {
    frames += 2;
    frames += steps / 6;
  }
  frames %= SECTORS_PER_SIDE;
  uint8_t sector = head_sector + 2; // one more than the next: a start that is just missed costs a turn
  sector += frames;
  return sector % SECTORS_PER_SIDE;
}

/** @brief DMA address bits 8-23 of a sector (0-9) in a slot. */
static uint16_t sector_page(uint8_t slot, uint8_t sector)
{
  uint8_t page = slot * SLOT_PAGES;
  page += sector * 2;
  return track_buffer_page + page;
}

static void copy_to_sector_buffer(uint16_t page)
{
  dma_series_list.src = page << 8;
  dma_series_list.src_bank = page >> 8;
  dma_series_list.dst = 0;
  dma_series_list.dst_bank = FDC_BUFFER_BANK;
  run_copy();
}

static void copy_from_sector_buffer(uint16_t page)
{
  dma_series_list.src = 0;
  dma_series_list.src_bank = FDC_BUFFER_BANK;
  dma_series_list.dst = page << 8;
  dma_series_list.dst_bank = page >> 8;
  run_copy();
}

/** @brief One sector as an INT job, which lets the raster splits in. */
static void run_copy(void)
{
  dma_series_list.command = 0;     // COPY
  dma_series_list.count = SECTOR_SIZE;
  dma_series_list.command_hi = 0;
  dma_series_list.modulo = 0;
  dma_series(1);
}

static void use_slot(uint8_t position)
{
  uint8_t slot = slot_order[position];
  while (position != 0) {
    uint8_t before = position - 1;
    slot_order[position] = slot_order[before];
    position = before;
  }
  slot_order[0] = slot;
}
