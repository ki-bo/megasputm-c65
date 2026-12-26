/* Track buffer of the disk on the C65: what read_whole_track and the sector cache in attic RAM do on
 * the MEGA65. A sector that is not held brings the ten sectors of its disk side with it, in one turn of the disk. The
 * eight sides used last stay in the REC, as the resources of a room lie next to each other in its LFL file.
 */

#pragma once

#include <stdint.h>

// code_diskio functions

/** @brief Drops all that is held: at the start, after a disk change, after a write to the disk. */
void track_buffer_init(void);

/**
  * @brief Drops all that is held and lends the last LENT_SLOTS slots to save_disk.c, until the next track_buffer_init
  */
void track_buffer_lend(void);

/** @brief 1 from track_buffer_lend to track_buffer_init */
uint8_t track_buffer_is_lent(void);

/**
  * @brief Copies a sector into the F011 sector buffer if it is held.
  *
  * @param disk_num Disk number (0-1, SAVE_DISK, SAVE_DISK + 1)
  * @param track Physical track number (0-79)
  * @param sector Sector of both sides, 0-19
  * @return 1 if the sector was held, else 0
  */
uint8_t track_buffer_get(uint8_t disk_num, uint8_t track, uint8_t sector);

/**
  * @brief Reads the disk side of a sector and leaves the sector in the F011 sector buffer.
  *
  * The right disk is in the drive and the motor runs. If any sector of the side is bad, the wanted one is read alone.
  *
  * @return 0 or the F011 status of the wanted sector (f011_finish_sector)
  */
uint8_t track_buffer_read(uint8_t disk_num, uint8_t track, uint8_t sector);
