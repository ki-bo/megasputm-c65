/* Files on the save disk of the C65: replaces the file reader and the writer of diskio.c
 * (diskio_file_exists, diskio_open_for_reading ... diskio_close_for_writing) by ones that report errors to the caller.
 *
 * A file goes through the REC as a whole: the writer collects it there and starts with the disk when it is complete, the
 * reader has read all of it before the first byte is used. So a bad disk leaves the game as it is, and a file that
 * cannot be written leaves the disk as it was. The place is the end of the track buffer (15 KB; the largest save has 12).
 *
 * Order of the writes: the file into free blocks, the BAM with these blocks taken, the directory entry, the BAM with the
 * blocks of the old file free. Each step is read back. Whatever goes wrong between two steps costs free blocks at most.
 *
 * Status of the functions here: 0, STATUS_REFUSED, or the status of a sector that could not be read or written (f011.s).
 * A read error on the way to a file that is looked for or loaded is shown to the player, who can try again. A save that
 * goes wrong just ends: the save screen says so.
 */

#include "diskio.h"
#include "gfx_c65.h"
#include "save_disk.h"
#include "util.h"
#include <stdint.h>
#include <string.h>

#pragma clang section text="code_save" rodata="cdata_save" data="data_save" bss="bss_save"

#define DIRECTORY_TRACK 40
#define FIRST_DIRECTORY_BLOCK 3
#define MAX_DIRECTORY_BLOCKS 37
#define TRACKS 80
#define BLOCKS_PER_TRACK 40
#define BLOCK_DATA 254
#define SECTOR_SIZE 512
#define FILE_SIZE_MAX 15360          // the lent slots of the track buffer
#define FILE_SECTORS_MAX 31          // sectors of 2 * 254 bytes
#define WRITE_TRIES 3
#define FDC_BUFFER_BANK 1            // the F011 sector buffer: chip RAM $10000
#define SAVE_BANK 1                  // this bank runs at $2000 and lies at chip $1e000
#define SAVE_BANK_OFFSET 0xc000
#define FDC_STATUS_A (*(volatile uint8_t *)0xd082)
#define FDC_STATUS_B (*(volatile uint8_t *)0xd083)
#define STATUS_A_PROTECTED 0x02
#define STATUS_B_DISK_IN 0x08

#define STATUS_REFUSED 1             // no such file, a disk or a file that is not as it has to be, no room
#define STATUS_NO_DISK 0x20          // as f011.s

extern const uint8_t save_heap_bank;  // save_disk.s: DMA address of the resource heap, bits 16-23
extern const uint16_t save_file_page; // the file in the REC, bits 8-23

struct directory_entry {
  uint8_t  next_track;               // only in the first entry of a block
  uint8_t  next_block;
  uint8_t  file_type;
  uint8_t  first_track;
  uint8_t  first_block;
  char     filename[16];
  uint8_t  unused[9];
  uint16_t file_size_blocks;
};

enum { SECTOR_BAM_LOW, SECTOR_BAM_HIGH, SECTOR_DIRECTORY, SECTOR_DATA };

static uint16_t file_size;
static uint16_t read_position;

static uint8_t bam_low[SECTOR_SIZE];           // 40/0 disk name, 40/1 BAM of the tracks 1-40
static uint8_t bam_high[SECTOR_SIZE];          // 40/2 BAM of the tracks 41-80, 40/3 the first directory block
static uint8_t directory_buffer[SECTOR_SIZE];  // any other directory sector
static uint8_t data_sector[SECTOR_SIZE];
static uint8_t check_sector[SECTOR_SIZE];

static uint8_t file_track[FILE_SECTORS_MAX];
static uint8_t file_sector[FILE_SECTORS_MAX];
static uint8_t file_sectors;
static uint8_t file_blocks;

static uint8_t directory_block;                // the block of the entry, or the last one of the directory
static struct directory_entry *entry;          // the file's, else a free one, else NULL
static uint8_t entry_found;

static const char game_disk_name[] = "ZAK MCKRACKEN";

static void copy_job(uint16_t src, uint8_t src_bank, uint16_t dst, uint8_t dst_bank, uint16_t count);
static void copy_to_file(uint16_t src, uint8_t src_bank, uint16_t position, uint16_t count);
static void copy_from_file(uint16_t position, uint8_t *target, uint16_t count);
static uint8_t disk_is_in(void);
static uint8_t read_sector(uint8_t track, uint8_t sector, uint8_t *target);
static uint8_t find_entry(const char *filename);
static uint8_t name_matches(const struct directory_entry *candidate, const char *filename);
static uint8_t *bam_entry_of(uint8_t track);
static uint8_t bam_is_good(void);
static uint8_t is_game_disk(void);
static uint8_t allocate_sectors(void);
static uint8_t allocate_sector(uint8_t index);
static uint8_t allocate_directory_block(void);
static void free_block(uint8_t track, uint8_t block);
static uint8_t free_old_file(uint8_t track, uint8_t block);
static void make_data_sector(uint8_t index);
static uint8_t *buffer_of(uint8_t kind);
static uint8_t write_buffer(uint8_t kind, uint8_t track, uint8_t sector);
static uint8_t check_buffer(uint8_t kind, uint8_t track, uint8_t sector);
static uint8_t write_and_check(uint8_t kind, uint8_t track, uint8_t sector);
static uint8_t write_data(void);
static uint8_t write_bam(void);
static uint8_t write_directory_block(uint8_t block);
static uint8_t start_directory_block(uint8_t block);
static uint8_t link_directory_block(uint8_t block);
static void fill_entry(const char *filename, uint8_t file_type);
static uint8_t write_file(const char *filename, uint8_t file_type);
static uint8_t read_file(const char *filename, uint8_t file_type);

//-----------------------------------------------------------------------------------------------
// the functions of diskio.h

/**
  * @brief Looks for a file on the disk in the drive
  *
  * The save screen asks for ten files in a row: the directory stays in the track buffer as long as the motor runs.
  *
  * @return 1 if it is there
  *
  * Code section: code_save
  */
uint8_t diskio_file_exists(const char *filename)
{
  uint8_t found = 0;
  uint8_t status;
  while (1) {
    save_drive_open_far(1);
    status = STATUS_NO_DISK;
    if (disk_is_in()) {
      status = find_entry(filename);
    }
    if (status == 0 || status == STATUS_REFUSED) {
      break;
    }
    save_drive_retry_far();
  }
  if (status == 0 && entry_found) {
    found = entry->file_type == FILE_TYPE_SEQ;
  }
  save_drive_close_far();
  return found;
}

/**
  * @brief Reads a whole file into the REC, for diskio_read
  *
  * @return 0, or STATUS_REFUSED if there is no such file or it is broken; the file is closed then
  *
  * Code section: code_save
  */
uint8_t diskio_open_for_reading(const char *filename, uint8_t file_type)
{
  uint8_t status;
  read_position = 0;
  while (1) {
    file_size = 0;
    save_drive_open_far(0);
    status = STATUS_NO_DISK;
    if (disk_is_in()) {
      status = read_file(filename, file_type);
    }
    if (status == 0 || status == STATUS_REFUSED) {
      break;
    }
    save_drive_retry_far();
  }
  if (status != 0) {
    save_drive_close_far();
  }
  return status;
}

/** @brief The next bytes of the file; the caller has seen to it that the file has them (diskio_get_file_size). */
void diskio_read(uint8_t *target_ptr, uint16_t size)
{
  while (size != 0) {
    // through our buffer: a DMA job does not see what the data window shows at the target
    uint16_t part = size;
    if (part > SECTOR_SIZE) {
      part = SECTOR_SIZE;
    }
    copy_from_file(read_position, data_sector, part);
    memcpy(target_ptr, data_sector, part);
    target_ptr += part;
    read_position += part;
    size -= part;
  }
}

void diskio_set_read_position(uint16_t position)
{
  read_position = position;
}

uint16_t diskio_get_file_size(void)
{
  return file_size;
}

void diskio_close_for_reading(void)
{
  save_drive_close_far();
}

void diskio_open_for_writing(void)
{
  save_drive_open_far(0);            // the REC of the file is ours from here on; the motor gets its speed meanwhile
  file_size = 0;
}

/**
  * @brief Adds bytes to the file in the REC
  *
  * @param data Bank 0 (what the RAM holds there, whatever the data window shows) or the resource heap
  *
  * Code section: code_save
  */
void diskio_write(const uint8_t __huge *data, uint16_t size)
{
  if (size == 0) {
    return;
  }
  uint16_t position = file_size;
  uint16_t new_size = position + size;
  if (new_size > FILE_SIZE_MAX || new_size < size) {
    file_size = FILE_SIZE_MAX + 1;   // diskio_close_for_writing reports it
    return;
  }
  file_size = new_size;
  uint16_t address = (uint16_t)(uint32_t)data;
  uint8_t bank = (uint8_t)((uint32_t)data >> 16);
  if (bank != 0) {
    // the resource heap: MEGASPUTM's $18000 on
    address -= 0x8000;
    bank = save_heap_bank;
  }
  copy_to_file(address, bank, position, size);
}

/**
  * @brief Writes the file to the disk in the drive
  *
  * @return 0, or a status if the file was not written: no disk, write protected, not a 1581 disk, a game disk, full,
  *         another file of that name, an error of the drive. An old file of the name is still there then.
  *
  * Code section: code_save
  */
uint8_t diskio_close_for_writing(const char *filename, uint8_t file_type)
{
  uint8_t status = STATUS_REFUSED;
  if (file_size != 0 && file_size <= FILE_SIZE_MAX && disk_is_in()) {
    uint8_t is_protected = FDC_STATUS_A & STATUS_A_PROTECTED;
    if (!is_protected) {
      status = write_file(filename, file_type);
    }
  }
  save_drive_close_far();
  return status;
}

//-----------------------------------------------------------------------------------------------
// memory

static void copy_job(uint16_t src, uint8_t src_bank, uint16_t dst, uint8_t dst_bank, uint16_t count)
{
  dma_series_list.command = DMA_COPY;
  dma_series_list.count = count;
  dma_series_list.src = src;
  dma_series_list.src_bank = src_bank;
  dma_series_list.dst = dst;
  dma_series_list.dst_bank = dst_bank;
  dma_series_list.command_hi = 0;
  dma_series_list.modulo = 0;
  dma_series(1);
}

static void copy_to_file(uint16_t src, uint8_t src_bank, uint16_t position, uint16_t count)
{
  uint16_t page = save_file_page + MSB(position);
  uint16_t dst = make16(LSB(position), LSB(page));
  copy_job(src, src_bank, dst, MSB(page), count);
}

static void copy_from_file(uint16_t position, uint8_t *target, uint16_t count)
{
  uint16_t page = save_file_page + MSB(position);
  uint16_t src = make16(LSB(position), LSB(page));
  uint16_t dst = (uint16_t)target + SAVE_BANK_OFFSET;
  copy_job(src, MSB(page), dst, SAVE_BANK, count);
}

//-----------------------------------------------------------------------------------------------
// the disk and its directory

static uint8_t disk_is_in(void)
{
  return (FDC_STATUS_B & STATUS_B_DISK_IN) != 0;
}

/** @brief A sector (track 1-80, sector 0-19) into a buffer of this bank. */
static uint8_t read_sector(uint8_t track, uint8_t sector, uint8_t *target)
{
  uint8_t status = save_drive_read_far(track, sector);
  if (status == 0) {
    uint16_t dst = (uint16_t)target + SAVE_BANK_OFFSET;
    copy_job(0, FDC_BUFFER_BANK, dst, SAVE_BANK, SECTOR_SIZE);
  }
  return status;
}

/**
  * @brief Looks for the file in the directory
  *
  * Sets entry_found, entry and directory_block: the file's entry, or the first free one, or NULL and the last block. The
  * sector of the entry is in bam_high (block 3) or directory_buffer; without an entry the last block's is.
  */
static uint8_t find_entry(const char *filename)
{
  uint8_t free_entry_block = 0;
  uint8_t block = FIRST_DIRECTORY_BLOCK;

  entry_found = 0;
  entry = NULL;
  for (uint8_t count = 0; count < MAX_DIRECTORY_BLOCKS; ++count) {
    uint8_t *buffer = directory_buffer;
    if (block == FIRST_DIRECTORY_BLOCK) {
      buffer = bam_high;
    }
    else if (free_entry_block > FIRST_DIRECTORY_BLOCK) {
      buffer = check_sector;         // directory_buffer has the free entry
    }
    uint8_t status = read_sector(DIRECTORY_TRACK, block / 2, buffer);
    if (status != 0) {
      return status;
    }
    uint8_t *block_data = buffer;
    if (block & 1) {
      block_data += 0x100;
    }
    uint8_t next_track = block_data[0];
    uint8_t next_block = block_data[1];
    struct directory_entry *candidate = (struct directory_entry *)block_data;
    for (uint8_t i = 0; i < 8; ++i) {
      if (candidate->file_type == 0) {
        if (free_entry_block == 0) {
          free_entry_block = block;
          entry = candidate;
        }
      }
      else if (name_matches(candidate, filename)) {
        entry_found = 1;
        entry = candidate;
        directory_block = block;
        if (buffer == check_sector) {
          memcpy(directory_buffer, check_sector, SECTOR_SIZE);
          uint16_t offset = (uint16_t)candidate - (uint16_t)check_sector;
          uint8_t *place = directory_buffer + offset;
          entry = (struct directory_entry *)place;
        }
        return 0;
      }
      ++candidate;
    }
    if (next_track == 0) {
      directory_block = block;
      if (free_entry_block != 0) {
        directory_block = free_entry_block;
      }
      return 0;
    }
    if (next_track != DIRECTORY_TRACK || next_block <= FIRST_DIRECTORY_BLOCK || next_block >= BLOCKS_PER_TRACK) {
      return STATUS_REFUSED;
    }
    block = next_block;
  }
  return STATUS_REFUSED;             // the chain runs in a circle
}

static uint8_t name_matches(const struct directory_entry *candidate, const char *filename)
{
  uint8_t ended = 0;
  for (uint8_t i = 0; i < 16; ++i) {
    uint8_t wanted = 0xa0;
    if (!ended) {
      wanted = filename[i];
      if (wanted == 0) {
        ended = 1;
        wanted = 0xa0;
      }
    }
    uint8_t character = candidate->filename[i];
    if (character != wanted) {
      return 0;
    }
  }
  return 1;
}

//-----------------------------------------------------------------------------------------------
// the BAM

/** @brief The BAM entry of a track (1-80): number of free blocks, 5 bytes with a bit per block, 1: free. */
static uint8_t *bam_entry_of(uint8_t track)
{
  uint8_t *base = bam_low + 0x110;
  uint8_t index = track - 1;
  if (index >= 40) {
    base = bam_high + 0x10;
    index -= 40;
  }
  uint8_t offset = index * 6;
  return base + offset;
}

/** @brief A 1581 disk whose BAM agrees with itself: only there blocks are taken and freed. */
static uint8_t bam_is_good(void)
{
  if (bam_low[0] != DIRECTORY_TRACK || bam_low[1] != FIRST_DIRECTORY_BLOCK || bam_low[2] != 0x44) {
    return 0;
  }
  if (bam_low[0x100] != DIRECTORY_TRACK || bam_low[0x101] != 2) {
    return 0;
  }
  if (bam_low[0x102] != 0x44 || bam_low[0x103] != 0xbb || bam_high[2] != 0x44 || bam_high[3] != 0xbb) {
    return 0;
  }
  for (uint8_t track = 1; track <= TRACKS; ++track) {
    uint8_t *bam_entry = bam_entry_of(track);
    uint8_t blocks = 0;
    for (uint8_t i = 1; i < 6; ++i) {
      uint8_t usage = bam_entry[i];
      while (usage != 0) {
        blocks += usage & 1;
        usage >>= 1;
      }
    }
    if (blocks != bam_entry[0]) {
      return 0;
    }
  }
  return 1;
}

static uint8_t is_game_disk(void)
{
  uint8_t length = sizeof(game_disk_name) - 1;
  for (uint8_t i = 0; i < length; ++i) {
    uint8_t character = game_disk_name[i];
    if (bam_low[4 + i] != character) {
      return 0;
    }
  }
  return bam_low[22] == 0x5a;        // ID Z1, Z2
}

/** @brief Takes the sectors of the file, from track 39 down, then from 41 up (as diskio.c). Returns 0 if the disk is full. */
static uint8_t allocate_sectors(void)
{
  uint16_t rest = file_size;
  file_blocks = 1;
  while (rest > BLOCK_DATA) {
    rest -= BLOCK_DATA;
    ++file_blocks;
  }
  file_sectors = file_blocks + 1;
  file_sectors >>= 1;

  for (uint8_t i = 0; i < file_sectors; ++i) {
    if (!allocate_sector(i)) {
      return 0;
    }
  }
  if (file_blocks & 1) {
    // the second block of the last sector is not used
    uint8_t last = file_sectors - 1;
    uint8_t block = file_sector[last] * 2;
    ++block;
    free_block(file_track[last], block);
  }
  return 1;
}

static uint8_t allocate_sector(uint8_t index)
{
  uint8_t track = DIRECTORY_TRACK - 1;
  uint8_t upwards = 0;
  if (index != 0) {
    track = file_track[index - 1];
    upwards = track > DIRECTORY_TRACK;
  }
  while (1) {
    uint8_t *bam_entry = bam_entry_of(track);
    if (bam_entry[0] >= 2) {
      uint8_t sector = 0;
      for (uint8_t i = 1; i < 6; ++i) {
        uint8_t mask = 3;
        for (uint8_t j = 0; j < 4; ++j) {
          uint8_t usage = bam_entry[i];
          if ((usage & mask) == mask) {
            bam_entry[i] = usage ^ mask;
            bam_entry[0] -= 2;
            file_track[index] = track;
            file_sector[index] = sector;
            return 1;
          }
          mask <<= 2;
          ++sector;
        }
      }
    }
    if (upwards) {
      ++track;
      if (track > TRACKS) {
        return 0;
      }
    }
    else {
      --track;
      if (track == 0) {
        track = DIRECTORY_TRACK + 1;
        upwards = 1;
      }
    }
  }
}

/** @brief Takes a free block of the directory track. Returns 0 if there is none. */
static uint8_t allocate_directory_block(void)
{
  uint8_t *bam_entry = bam_entry_of(DIRECTORY_TRACK);
  uint8_t block = 0;
  for (uint8_t i = 1; i < 6; ++i) {
    uint8_t mask = 1;
    for (uint8_t j = 0; j < 8; ++j) {
      uint8_t usage = bam_entry[i];
      if ((usage & mask) && block > FIRST_DIRECTORY_BLOCK) {
        bam_entry[i] = usage ^ mask;
        --bam_entry[0];
        return block;
      }
      mask <<= 1;
      ++block;
    }
  }
  return 0;
}

static void free_block(uint8_t track, uint8_t block)
{
  uint8_t *bam_entry = bam_entry_of(track);
  uint8_t index = block / 8;
  ++index;
  uint8_t mask = 1;
  for (uint8_t bit = block & 7; bit != 0; --bit) {
    mask <<= 1;
  }
  uint8_t usage = bam_entry[index];
  if (!(usage & mask)) {
    bam_entry[index] = usage | mask;
    ++bam_entry[0];
  }
}

/**
  * @brief Frees the blocks of the file that was replaced, in the BAM in memory
  *
  * @return 1 if the whole chain was good; else the BAM in memory is not to be written
  */
static uint8_t free_old_file(uint8_t track, uint8_t block)
{
  uint8_t blocks = 0;
  while (track != 0) {
    if (track > TRACKS || track == DIRECTORY_TRACK || block >= BLOCKS_PER_TRACK) {
      return 0;
    }
    if (blocks == 2 * FILE_SECTORS_MAX) {
      return 0;                      // none of our files, or a circle
    }
    ++blocks;
    uint8_t status = read_sector(track, block / 2, check_sector);
    if (status != 0) {
      return 0;
    }
    free_block(track, block);
    uint8_t *link = check_sector;
    if (block & 1) {
      link += 0x100;
    }
    track = link[0];
    block = link[1];
  }
  return 1;
}

//-----------------------------------------------------------------------------------------------
// writing

/** @brief Puts a sector of the file together in data_sector: two blocks, each a link and 254 bytes. */
static void make_data_sector(uint8_t index)
{
  memset(data_sector, 0, SECTOR_SIZE);
  uint16_t position = 0;
  for (uint8_t i = 0; i < index; ++i) {
    position += 2 * BLOCK_DATA;
  }
  uint8_t *block = data_sector;
  for (uint8_t half = 0; half < 2; ++half) {
    uint16_t rest = file_size - position;
    if (rest <= BLOCK_DATA) {
      uint8_t last = (uint8_t)rest;
      block[0] = 0;
      block[1] = last + 1;           // the last byte that counts
      copy_from_file(position, block + 2, rest);
      return;
    }
    uint8_t next = index + half;
    uint8_t next_block = file_sector[next] * 2;
    if (half == 0) {
      ++next_block;
    }
    block[0] = file_track[next];
    block[1] = next_block;
    copy_from_file(position, block + 2, BLOCK_DATA);
    position += BLOCK_DATA;
    block += 0x100;
  }
}

static uint8_t *buffer_of(uint8_t kind)
{
  if (kind == SECTOR_BAM_LOW) {
    return bam_low;
  }
  if (kind == SECTOR_BAM_HIGH) {
    return bam_high;
  }
  if (kind == SECTOR_DIRECTORY) {
    return directory_buffer;
  }
  return data_sector;
}

static uint8_t write_buffer(uint8_t kind, uint8_t track, uint8_t sector)
{
  uint8_t *buffer = buffer_of(kind);
  uint16_t src = (uint16_t)buffer + SAVE_BANK_OFFSET;
  copy_job(src, SAVE_BANK, 0, FDC_BUFFER_BANK, SECTOR_SIZE);
  return save_drive_write_far(track, sector);
}

/** @brief 0 if the disk has the contents of the buffer. */
static uint8_t check_buffer(uint8_t kind, uint8_t track, uint8_t sector)
{
  uint8_t status = read_sector(track, sector, check_sector);
  if (status != 0) {
    return status;
  }
  uint8_t *buffer = buffer_of(kind);
  if (memcmp(buffer, check_sector, SECTOR_SIZE) != 0) {
    return STATUS_REFUSED;
  }
  return 0;
}

static uint8_t write_and_check(uint8_t kind, uint8_t track, uint8_t sector)
{
  uint8_t status = STATUS_REFUSED;
  for (uint8_t i = 0; i < WRITE_TRIES; ++i) {
    status = write_buffer(kind, track, sector);
    if (status != 0) {
      break;                         // the F011 layer has tried it 4 times
    }
    status = check_buffer(kind, track, sector);
    if (status == 0) {
      break;
    }
  }
  return status;
}

/**
  * @brief Writes the sectors of the file and reads them back
  *
  * Every other sector first, then those between: the next sector but one is reached in the same turn of the disk.
  */
static uint8_t write_data(void)
{
  uint8_t status;
  for (uint8_t start = 0; start < 2; ++start) {
    for (uint8_t i = start; i < file_sectors; i += 2) {
      make_data_sector(i);
      status = write_buffer(SECTOR_DATA, file_track[i], file_sector[i]);
      if (status != 0) {
        return status;
      }
    }
  }
  for (uint8_t i = 0; i < file_sectors; ++i) {
    make_data_sector(i);
    status = check_buffer(SECTOR_DATA, file_track[i], file_sector[i]);
    if (status != 0) {
      status = write_and_check(SECTOR_DATA, file_track[i], file_sector[i]);
      if (status != 0) {
        return status;
      }
    }
  }
  return 0;
}

static uint8_t write_bam(void)
{
  uint8_t status = write_and_check(SECTOR_BAM_LOW, DIRECTORY_TRACK, 0);
  if (status == 0) {
    status = write_and_check(SECTOR_BAM_HIGH, DIRECTORY_TRACK, 1);
  }
  return status;
}

static uint8_t write_directory_block(uint8_t block)
{
  if (block == FIRST_DIRECTORY_BLOCK) {
    return write_and_check(SECTOR_BAM_HIGH, DIRECTORY_TRACK, 1);
  }
  return write_and_check(SECTOR_DIRECTORY, DIRECTORY_TRACK, block / 2);
}

/** @brief An empty directory block in directory_buffer; entry: its first one. */
static uint8_t start_directory_block(uint8_t block)
{
  uint8_t status = read_sector(DIRECTORY_TRACK, block / 2, directory_buffer);
  uint8_t *block_data = directory_buffer;
  if (block & 1) {
    block_data += 0x100;
  }
  memset(block_data, 0, 0x100);
  block_data[1] = 0xff;
  entry = (struct directory_entry *)block_data;
  return status;
}

/** @brief The link from directory_block, the last one so far, to a new block that is on the disk already. */
static uint8_t link_directory_block(uint8_t block)
{
  uint8_t *block_data = bam_high;
  if (directory_block != FIRST_DIRECTORY_BLOCK) {
    uint8_t status = read_sector(DIRECTORY_TRACK, directory_block / 2, directory_buffer);
    if (status != 0) {
      return status;
    }
    block_data = directory_buffer;
  }
  if (directory_block & 1) {
    block_data += 0x100;
  }
  block_data[0] = DIRECTORY_TRACK;
  block_data[1] = block;
  return write_directory_block(directory_block);
}

/** @brief The entry gets the name, if it is new, and the blocks of the file. */
static void fill_entry(const char *filename, uint8_t file_type)
{
  if (!entry_found) {
    uint8_t next_track = entry->next_track;     // the link of the block, if this is its first entry
    uint8_t next_block = entry->next_block;
    memset(entry, 0, sizeof(struct directory_entry));
    entry->next_track = next_track;
    entry->next_block = next_block;
    entry->file_type = file_type;
    memset(entry->filename, 0xa0, 16);
    uint8_t length = strlen(filename);
    memcpy(entry->filename, filename, length);
  }
  uint8_t first_block = file_sector[0] * 2;
  entry->first_track = file_track[0];
  entry->first_block = first_block;
  entry->file_size_blocks = file_blocks;
}

static uint8_t write_file(const char *filename, uint8_t file_type)
{
  uint8_t status = read_sector(DIRECTORY_TRACK, 0, bam_low);
  if (status != 0) {
    return status;
  }
  status = find_entry(filename);     // its first block brings the second half of the BAM
  if (status != 0) {
    return status;
  }
  if (!bam_is_good() || is_game_disk()) {
    return STATUS_REFUSED;
  }
  if (entry_found && entry->file_type != file_type) {
    return STATUS_REFUSED;           // locked, not closed or no save: not ours to replace
  }
  uint8_t new_directory_block = 0;
  if (entry == NULL) {
    new_directory_block = allocate_directory_block();
    if (new_directory_block == 0) {
      return STATUS_REFUSED;
    }
  }
  if (!allocate_sectors()) {
    return STATUS_REFUSED;
  }

  status = write_data();
  if (status == 0) {
    status = write_bam();
  }
  if (status != 0) {
    return status;
  }

  if (new_directory_block != 0) {
    status = start_directory_block(new_directory_block);
    if (status != 0) {
      return status;
    }
  }
  uint8_t old_track = entry->first_track;
  uint8_t old_block = entry->first_block;
  fill_entry(filename, file_type);
  if (new_directory_block != 0) {
    status = write_directory_block(new_directory_block);
    if (status == 0) {
      status = link_directory_block(new_directory_block);
    }
  }
  else {
    status = write_directory_block(directory_block);
  }
  if (status != 0) {
    return status;
  }

  // the new file is there: blocks of the old one that cannot be freed stay taken
  if (entry_found) {
    if (free_old_file(old_track, old_block)) {
      write_bam();
    }
  }
  return 0;
}

//-----------------------------------------------------------------------------------------------
// reading

static uint8_t read_file(const char *filename, uint8_t file_type)
{
  uint8_t status = find_entry(filename);
  if (status != 0) {
    return status;
  }
  if (!entry_found || entry->file_type != file_type) {
    return STATUS_REFUSED;
  }
  uint8_t track = entry->first_track;
  uint8_t block = entry->first_block;
  while (track != 0) {
    if (track > TRACKS || block >= BLOCKS_PER_TRACK) {
      return STATUS_REFUSED;
    }
    status = read_sector(track, block / 2, data_sector);
    if (status != 0) {
      return status;
    }
    uint8_t *block_data = data_sector;
    if (block & 1) {
      block_data += 0x100;
    }
    track = block_data[0];
    block = block_data[1];
    uint8_t count = BLOCK_DATA;
    if (track == 0) {
      if (block < 2) {
        return STATUS_REFUSED;
      }
      count = block - 1;
    }
    uint16_t new_size = file_size + count;
    if (new_size > FILE_SIZE_MAX) {
      return STATUS_REFUSED;         // no save, or a circle
    }
    uint16_t src = (uint16_t)block_data + 2;
    src += SAVE_BANK_OFFSET;
    copy_to_file(src, SAVE_BANK, file_size, count);
    file_size = new_size;
  }
  return 0;
}
