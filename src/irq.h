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

extern volatile uint8_t raster_irq_counter;
extern volatile uint8_t jiffy_quarters;

// code_init functions
void irq_setup_handlers(void);

// code_main functions
uint8_t irq_wait_for_jiffy_timer(void);
void irq_wait_vsync(void);

// code_main interrupt handlers
void irq_main_handler(void);
void irq_nmi_handler(void);
