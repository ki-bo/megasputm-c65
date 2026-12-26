/* The values of the save disk that differ from game to game, and the slots of the track
 * buffer it takes. For save_disk.c, vm.c, track_buffer.c and save_disk.s: only #define here, as as6502 reads it too.
 */

#pragma once

// the files: the name ends with the slot, one character
#define SAVE_NAME "ZAK.SAV."
#define FIRST_SLOT '0'

// The save screen of the game: does the player want to load? Script 7 has the object of the button, 703 save, 704 load
#define SAVE_SCREEN_IS_LOAD (VAR_DIRECT8(121) == LSB(704))

// The game disks: a C name, the two characters of the disk ID (second 0: any) and the disk's name, as make_disks.py has
// them. Each game needs an ID of its own; the first line that fits counts. They get no saves, but for the one with a 1 at
// the end, if the game was started from it (make_disks.py keeps the room). One of another version or language is refused
#define GAME_DISKS(GAME_DISK) \
  GAME_DISK(zak_disk_1, 'Z', '1', "ZAK MCKRACKEN", 1) \
  GAME_DISK(zak, 'Z', 0, "ZAK MCKRACKEN", 0) \
  GAME_DISK(mm, 'M', '1', "MANIAC MANSION", 0)

// The game saves on its disk 1: the question for a save disk names it (ui_strings.c)
#define SAVES_ON_DISK_1

// The most that a saved game has besides the things that are carried (checked in savegame.c); make_disks.py has it too
#define SAVE_SIZE_FIXED 3700

// The bank of save_disk.c for the DMA: it runs at $2000 and lies at chip $1e000. The offset is that to the CPU address
#define SAVE_BANK 1
#define SAVE_BANK_OFFSET 0xc000

// The track buffer (its size: rec_track_buffer in c65-sputm.scm) and its last slots, which hold the file: at most 6, as
// FILE_SIZE_MAX is an int
#define TRACK_SLOTS 8
#define TRACK_SLOT_SIZE 5120         // 10 sectors of 512 bytes
#define LENT_SLOTS 3

// what follows from the above
#define SLOT_AT ((uint8_t)(sizeof(SAVE_NAME) - 1))              // place of the slot in the name
#define FILE_SIZE_MAX (LENT_SLOTS * TRACK_SLOT_SIZE)
#define FILE_SECTORS_MAX ((FILE_SIZE_MAX + 507) / 508)          // sectors of 2 * 254 bytes
