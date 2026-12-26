/* Files on the save disk of the C65: what save_disk.c has besides the functions of diskio.h
 * that it replaces.
 */

#pragma once

#include <stdint.h>

#define SAVE_DISK 0xfc               // disk number of the save disk in the track buffer, + 1 in drive 1

#define STAMP_SIZE 4
extern uint8_t game_stamp[STAMP_SIZE];   // diskio.c: that of the disks the game runs from

// save_disk.c, code_save
void diskio_set_read_position(uint16_t position);
uint16_t diskio_get_file_size(void);

// savegame.c, code_save
uint8_t savegame_open(const char *filename, const uint8_t *magic, uint8_t version);

// diskio.c, code_diskio, called through map.s from the bank of save_disk.c
void save_drive_open_far(uint8_t keep_sides);
void save_drive_close_far(void);
void save_drive_ask_far(uint8_t text);   // message (UI_STR_SAVE_...), RETURN or the override key; the drive has to be opened again
uint8_t save_drive_change_far(void);     // the next open takes the other drive; 0: there is none
uint8_t save_drive_read_far(uint8_t track, uint8_t sector);
uint8_t save_drive_write_far(uint8_t track, uint8_t sector);
