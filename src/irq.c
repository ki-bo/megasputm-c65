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

#include "irq.h"
#include "io.h"
#include "gfx.h"
#include "input.h"
#include "map.h"
#include "sound_mod.h"
#include "sound_sid.h"
#include "util.h"
#include "vm.h"

#pragma clang section text="code_init" rodata="cdata_init" data="data_init" bss="zdata"

/**
  * @brief Setup interrupt routine for CIA and raster interrupt.
  *
  * Code section: code_init
  */
void irq_setup_handlers(void)
{
  // We are setting up the handlers with their final addresses here,
  // but be aware that the code for those handlers has not yet been loaded
  // into memory (the handlers are in section code_main). This will happen 
  // later in the main function. It is not a problem, as interrupts are disabled 
  // until VM is starting up.
  CPU_VECTORS.nmi = &irq_nmi_handler;
  CPU_VECTORS.irq = &irq_main_handler;

  VICIV.rasterline = 252;
  VICIV.ctrl1 &= 0x7f;
  VICIV.imr = 0x01;  // enable raster interrupt
  VICIV.irr = VICIV.irr; // clear pending interrupts

  //CIA1.icr = 0x7f; // disable CIA1 interrupts
  CIA2.icr = 0x7f; // disable CIA2 interrupts
  CIA1.icr; // volatile reads will ack pending irqs
  CIA2.icr;
}

#pragma clang section text="code_main" rodata="cdata_main" data="data_main" bss="zdata"

/// Counter increased every frame by a raster interrupt
volatile uint8_t raster_irq_counter;
volatile uint8_t jiffy_quarters;

/**
  * @brief Waits for the next jiffy timer increase.
  *
  * The jiffy counter is updated every raster irq. This function will block until the jiffy
  * counter is updated the next time.
  * 
  * @return The number of jiffies that have passed since the last call to this function.
  *
  * Code section: code_gfx
  */
uint8_t irq_wait_for_jiffy_timer(void)
{
  static uint8_t last_raster_irq_counter = 0;
  while (last_raster_irq_counter == raster_irq_counter);
  uint8_t elapsed_jiffies = raster_irq_counter - last_raster_irq_counter;
  last_raster_irq_counter = raster_irq_counter;
  return elapsed_jiffies;
}

/**
  * @brief Waits for the next frame.
  *
  * Code section: code_gfx
  */
void irq_wait_vsync(void)
{
  uint8_t counter = raster_irq_counter;
  while (counter == raster_irq_counter);
}

/**
  * @brief Raster interrupt routine.
  *
  * This function is called every frame. It updates the cursor position and
  * appearance. A raster_irq counter is updated which will drive the timing
  * of the non-interrupt main loop and scripts. It is also used as vsync
  * trigger to control the timing of the screen updates.
  *
  * This irq function is placed in the code_main section to make sure it is always
  * visible and never overlayed by other banked code or data.
  *
  * Code section: code_main
  */
__attribute__((interrupt()))
void irq_main_handler(void)
{
  if (!(VICIV.irr & 0x01)) {
    // not a raster interrupt, ignore
    return;
  }

  util_flags |= UTIL_FLAGS_IS_IRQ;

  ++raster_irq_counter;
  if (jiffy_quarters < 0xf0) {
    jiffy_quarters += ntsc ? 4 : 5;
  }

  input_update();

  if (script_watchdog < WATCHDOG_TIMEOUT) {
    ++script_watchdog;
  }

  // set gfx MAP
  __asm(" lda #0x20\n"
        " ldx #0x21\n"
        " ldy #0\n"
        " ldz #0\n"
        " map\n"
        " eom\n"
        :
        :
        : "a", "x", "y", "z");
  gfx_update_cursor(script_watchdog == WATCHDOG_TIMEOUT);

  /*
  if (flashlight_irq_update) {
    // set gfx2 MAP
    __asm(" lda #0xe0\n"
          " ldx #0x20\n"
          " ldy #0x00\n"
          " ldz #0x00\n"
          " map\n"
          " eom\n"
          :
          :
          : "a", "x", "y", "z");

    gfx2_update_flashlight();
  }
  */

  // set sound MAP
  __asm(" lda #0x40\n"
        " ldx #0x21\n"
        " ldy #0\n"
        " ldz #0\n"
        " map\n"
        " eom\n"
        :
        :
        : "a", "x", "y", "z");

  if (!game_paused) {
    if (use_sid_sounds) {
      c64_sound_update();
    }
    else {
      sound_process();
    }
  }

  restore_math_registers();
  util_flags &= ~UTIL_FLAGS_IS_IRQ;

  VICIV.irr = VICIV.irr; // ack interrupt

  // restore MAP
  __asm(" .extern map_regs\n"
        " ldq map_regs\n"
        " map\n"
        " eom\n"
        :
        :
        : "a", "x", "y", "z");
}

__attribute__((interrupt()))
void irq_nmi_handler(void)
{
}
