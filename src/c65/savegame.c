/* Check of a saved game before it is loaded: vm_load_game writes over the game that runs, so a
 * file that is damaged or none of ours has to be known before.
 */

#include "actor.h"
#include "diskio.h"
#include "save_disk.h"
#include "save_disk_config.h"
#include "vm.h"
#include <stddef.h>
#include <stdint.h>

#pragma clang section text="code_save" rodata="cdata_save" data="data_save" bss="bss_save"

#define MAGIC_SIZE 7
#define PALETTE_SIZE 0x300
#define PALETTE_COLOURS 16   // used of it; the byte behind them is the version of the game data

static struct object_code *saved_objects[MAX_INVENTORY];

#ifdef SAVE_SIZE_FIXED
// What vm_save_game writes besides the things that are carried, with as many locked resources as it can note. Here the
// compiler counts padding too, which the structures do not have in memory: 8 bytes
_Static_assert(MAGIC_SIZE + 1 + sizeof(struct vm) + sizeof(actors_t) + 1 + 2 * 255 + PALETTE_SIZE <= SAVE_SIZE_FIXED,
               "make_disks.py keeps too little room for saved games on the game disk");
#endif

static uint8_t is_complete(const uint8_t *magic, uint8_t version);

/**
  * @brief Opens a saved game and leaves the read position behind magic and version, at vm_state
  *
  * @return 0, or 1 if there is none that can be loaded; the file is closed then
  *
  * Code section: code_save
  */
uint8_t savegame_open(const char *filename, const uint8_t *magic, uint8_t version)
{
  if (diskio_open_for_reading(filename, FILE_TYPE_SEQ)) {
    return 1;
  }
  if (!is_complete(magic, version)) {
    diskio_close_for_reading();
    return 1;
  }
  diskio_set_read_position(MAGIC_SIZE + 1);
  return 0;
}

/** @brief The header is ours, the parts that vm_save_game writes (vm.c) end where the file ends, and it is of these game data. */
static uint8_t is_complete(const uint8_t *magic, uint8_t version)
{
  uint16_t size = diskio_get_file_size();
  uint16_t position = MAGIC_SIZE + 1 + sizeof(vm_state);
  if (size < position) {
    return 0;
  }

  uint8_t header[MAGIC_SIZE + 1];
  diskio_read(header, sizeof(header));
  for (uint8_t i = 0; i < MAGIC_SIZE; ++i) {
    if (header[i] != magic[i]) {
      return 0;
    }
  }
  if (header[MAGIC_SIZE] != version) {
    return 0;
  }

  uint16_t objects_at = MAGIC_SIZE + 1 + offsetof(struct vm, inv_objects);
  diskio_set_read_position(objects_at);
  diskio_read((uint8_t *)saved_objects, sizeof(saved_objects));
  uint16_t left;
  for (uint8_t i = 0; i < MAX_INVENTORY; ++i) {
    if (saved_objects[i] == NULL) {
      continue;
    }
    left = size - position;
    if (left < sizeof(struct object_code)) {
      return 0;
    }
    uint16_t object_size;
    diskio_set_read_position(position);
    diskio_read((uint8_t *)&object_size, 2);
    if (object_size < sizeof(struct object_code) || object_size > left) {
      return 0;
    }
    position += object_size;
  }

  left = size - position;
  if (left < sizeof(actors) + 1) {
    return 0;
  }
  position += sizeof(actors);
  uint8_t num_locked_resources;
  diskio_set_read_position(position);
  diskio_read(&num_locked_resources, 1);
  position += 1;
  position += num_locked_resources;
  position += num_locked_resources;
  uint16_t version_at = position + PALETTE_COLOURS;
  position += PALETTE_SIZE;
  if (position != size) {
    return 0;
  }

  // The scripts of another version or language are not the same, and a script that runs would go on in the middle of a
  // command. 0: saved before this was noted.
  uint8_t saved_version;
  diskio_set_read_position(version_at);
  diskio_read(&saved_version, 1);
  if (saved_version == 0) {
    return 1;
  }
  --saved_version;
  return saved_version == data_version;
}
