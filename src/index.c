/* MEGASPUTM - Graphic Adventure Engine for the MEGA65
 *
 * MEGASPUTM is the legal property of its developers, whose names
 * are too numerous to list here. Please refer to the COPYRIGHT
 * file distributed with this source distribution.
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

#include "vm.h"
#pragma clang section data="cdata_diskio"

char disk_header[29] = { 0x28, 0x03, 0x44, 0x00, 
                         'Z', 'A', 'K', ' ', 'M', 'C', 'K', 'R', 'A', 'C', 'K', 'E', 'N', 0xa0, 0xa0, 0xa0, 
                         0xa0, 0xa0, 
                         'Z', 0x00,
                         0xa0, 0x33, 0x44, 0xa0, 0xa0 };

uint16_t index_lang_chks[LANG_COUNT] = {
  [LANG_EN] = 0x8213,
  [LANG_DE] = 0xcfe5 // change this to the correct checksum for ZAK DE
};

char disk_image[] = "zak0.d81";
char disk_saves[] = "zaksaves.d81";
