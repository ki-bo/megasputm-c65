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

#pragma once

#include <stdint.h>

// code_main bank forwarding functions
void fwd_gfxmem_reset(uint16_t char_start, uint16_t char_end);
uint16_t fwd_gfxmem_alloc(uint16_t num_chars);
void fwd_gfxmem_free(uint16_t char_start);

// code_resmgr functions
void gfxmem_reset(uint16_t char_start, uint16_t char_end);
uint16_t gfxmem_alloc(uint16_t num_chars);
void gfxmem_free(uint16_t char_start);
