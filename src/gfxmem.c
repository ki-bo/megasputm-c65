/* MEGASPUTM - Graphic Adventure Engine for the MEGA65
 *
 * Copyright (C) 2023-2024 Robert Steffens
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "gfxmem.h"
#include "error.h"
#include "map.h"
#include "util.h"
#include <string.h>

#define MAX_BLOCKS 48

#pragma clang section text="code_main"
void fwd_gfxmem_reset(uint16_t char_start, uint16_t char_end)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_MAIN_PRIV
  //debug_out("reset mem to %x", char_start);
  gfxmem_reset(char_start, char_end);
}

uint16_t fwd_gfxmem_alloc(uint16_t num_chars)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_MAIN_PRIV
  //uint16_t res = gfxmem_alloc(num_chars);
  //debug_out("Allocating %u chars at %x", num_chars, res);
  return gfxmem_alloc(num_chars);
  //return res;
}

void fwd_gfxmem_free(uint16_t char_start)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_MAIN_PRIV
  //debug_out("Freeing at %x", char_start);
  gfxmem_free(char_start);
}

#pragma clang section text="code_main_private" rodata="cdata_main_private" data="data_main_private" bss="zdata"

static uint16_t blocks_start[MAX_BLOCKS];
static uint16_t blocks_end[MAX_BLOCKS];
static uint8_t  next_block[MAX_BLOCKS];

void gfxmem_reset(uint16_t char_start, uint16_t char_end)
{
  blocks_start[0] = char_start;
  blocks_end[0] = char_start;
  next_block[0] = 1;
  blocks_start[1] = char_end;
  blocks_end[1] = char_end;
  next_block[1] = 0;  

  for (uint8_t i = 2; i < MAX_BLOCKS; ++i) {
    next_block[i] = 0x80;
  }
}

uint16_t gfxmem_alloc(uint16_t num_chars)
{
  if (num_chars == 0) {
    return 0;
  }

  uint8_t block = 0;
  uint16_t end = blocks_end[block];

  do {
    uint16_t next_start = blocks_start[next_block[block]];
    uint16_t gap = next_start - end;

    if (gap >= num_chars) {
      // found a gap
      // iterate over blocks to find a block not yet used in the linked list (next_block == 0)
      // start at block 2 as blocks 0 and 1 are used for the start and end of the list
      uint8_t new_block = 2;
      while (!(next_block[new_block] & 0x80)) {
        ++new_block;
        if (new_block == MAX_BLOCKS) {
          return 0;
        }
      }

      // prepare new block and insert it into the linked list
      blocks_start[new_block] = end;
      blocks_end[new_block] = end + num_chars;
      next_block[new_block] = next_block[block];
      next_block[block] = new_block;

      return end;
    }

    block = next_block[block];
    end = blocks_end[block];
  }
  while (next_block[block]);

  return 0;
}

void gfxmem_free(uint16_t char_start)
{
  if (char_start == 0) {
    return;
  }

  uint8_t prev_block = 0;
  uint8_t block = next_block[0];

  while (next_block[block]) {
    if (char_start == blocks_start[block]) {
      next_block[prev_block] = next_block[block];
      next_block[block] = 0x80;
      return;
    }

    prev_block = block;
    block = next_block[block];
  }

  fatal_error(ERR_GFXMEM_FREE_FAILED);
}

