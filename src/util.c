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

#include "util.h"
#include "dma.h"
#include "diskio.h"
#include "map.h"
#include "memory.h"
#include <stdint.h>
#include <stdio.h>

char msg[80];

extern inline int16_t i16_div_by_8(int16_t x);
extern inline int16_t i16_div_by_256(int16_t x);
extern inline uint8_t abs8(int8_t x);

uint8_t __attribute__((zpage)) util_flags;
uint32_t save_multina;
uint32_t save_multinb;

static void save_math_registers(void);

void fatal_error_int(uint8_t error)
{
  uint8_t len = sprintf(msg, "Fatal error: %u", error);
  debug_msg(msg);

#ifdef C65
  // The MEGA65's screen and colour RAM are not here (the text screen is the text unit's): red border, the
  // message stays in `msg`.
  (void)len;
  *(volatile uint8_t *)0xd020 = 2;
#else
  // also report error on screen, otherwise users won't be able to report them easily
  __auto_type screen_ptr = FAR_U16_PTR(SCREEN_RAM);
  __auto_type colram_ptr = FAR_U16_PTR(COLRAM);
  for (uint8_t i = 0; i < 40; ++i) {
    screen_ptr[i] = i < len ? msg[i] : ' ';
    colram_ptr[i] = 0x0100;
  }
#endif

  MAP_CS_DISKIO
  while (1) {
    diskio_check_motor_off(1);
  }
}

void debug_msg(char* msg)
{
#ifdef DEBUG
  while (*msg) {
    __asm (" sta 0xd643\n"
           " clv"
           :           /* no output operands */
           : "Ka"(*msg) /* input operands */
           : "a" /* clobber list */);
    msg++;
  }
  __asm (" lda #0x0d\n"
         " sta 0xd643\n"
         " clv\n"
         " lda #0x0a\n"
         " sta 0xd643\n"
         " clv"
         : /* no output operands */
         : /* no input operands*/
         : "a" /* clobber list */);
#endif
}

void debug_msg2(char* msg)
{
#ifdef DEBUG
  while (*msg) {
    __asm (" sta 0xd643\n"
           " clv"
           :           /* no output operands */
           : "Ka"(*msg) /* input operands */
           : "a" /* clobber list */);
    msg++;
  }
#endif
}

#ifndef C65
// The C65 has DMA helpers and software maths of its own.
void __far *memcpy_to_bank(void __far *dest, const void *src, size_t n)
{
  global_dma.no_opt.end_of_options = 0;
  global_dma.no_opt.command        = 0;      // DMA copy command
  global_dma.no_opt.count          = n;
  global_dma.no_opt.src_addr       = (uint16_t)src;
  global_dma.no_opt.src_bank       = 0;
  global_dma.no_opt.dst_addr       = (uint16_t)dest;
  global_dma.no_opt.dst_bank       = BANK(dest);
  dma_trigger_global();
  return dest; 
}

void __far *memcpy_chipram(void __far *dest, const void __far *src, size_t n)
{
  global_dma.no_opt.end_of_options = 0;
  global_dma.no_opt.command        = 0;      // DMA copy command
  global_dma.no_opt.count          = n;
  global_dma.no_opt.src_addr       = LSB16(src);
  global_dma.no_opt.src_bank       = BANK(src);
  global_dma.no_opt.dst_addr       = LSB16(dest);
  global_dma.no_opt.dst_bank       = BANK(dest);
  dma_trigger_global();
  return dest;
}

void __far *memcpy_far(void __far *dest, const void __far *src, size_t n)
{
  __asm(" lda #0\n"
        " sta zp:global_dma+4\n" // end_of_options
        " sta zp:global_dma+5\n" // command
        " sta 0xd701\n"
        " lda #0x80\n"
        " sta zp:global_dma\n"
        " inc a\n"
        " sta zp:global_dma+2\n"
        " ldq zp:_Zp+4\n"       // src address
        " stq zp:global_dma+8\n"
        " aslq q\n"
        " aslq q\n"
        " aslq q\n"
        " aslq q\n"
        " stz zp:global_dma+1\n"
        " ldq zp:_Zp\n"         // dest address
        " stq zp:global_dma+11\n"
        " aslq q\n"
        " aslq q\n"
        " aslq q\n"
        " aslq q\n"
        " stz zp:global_dma+3\n"
        " lda #0xf0\n"
        " trb zp:global_dma+10\n"
        " trb zp:global_dma+13\n"
        " ldz #0\n"
        " ldq (zp:_Vsp),z\n"
        " sta zp:global_dma+6\n"   // count
        " stx zp:global_dma+7\n"
        " lda #.byte0 global_dma\n"
        " sta 0xd705\n"
        :
        :
        : "a", "x", "y", "z"
  );
  return 0;
}

void __far *memset20(void __far *s, int c, size_t n)
{
  global_dma.no_opt.end_of_options = 0;
  global_dma.no_opt.command        = 0x03;      // DMA fill command
  global_dma.no_opt.count          = n;
  global_dma.no_opt.fill_byte      = LSB(c);
  global_dma.no_opt.dst_addr       = LSB16(s);
  global_dma.no_opt.dst_bank       = BANK(s);
  dma_trigger_global();
  return s;
}

void __far *memset32(void __far *s, uint32_t c, size_t n)
{
  global_dma.single_opt.end_of_options = 0;
  global_dma.single_opt.opt_token      = 0x81;
  global_dma.single_opt.opt_arg        = 0xff;
  global_dma.single_opt.command        = 0x03;      // DMA fill command
  global_dma.single_opt.count          = n;
  global_dma.single_opt.fill_byte      = LSB(c);
  global_dma.single_opt.dst_addr       = LSB16(s);
  global_dma.single_opt.dst_bank       = BANK(s);
  dma_trigger_global();
  return s;
}

/**
 * @brief Hardware-accelerated 16x16 -> 16-bit unsigned multiply (low word)
 */
uint16_t hw_mul16(uint16_t a, uint16_t b)
{
  if (util_flags & UTIL_FLAGS_IS_IRQ) {
    save_math_registers();
  }
  else {
    util_flags |= UTIL_FLAGS_MULT_IN_PROGRESS;
  }

  MATH.multina16 = a;
  MATH.multinb16 = b;
  uint16_t result = MATH.multout16;
  
  if (!(util_flags & UTIL_FLAGS_IS_IRQ)) {
    util_flags &= ~UTIL_FLAGS_MULT_IN_PROGRESS;
  }

  return result;
}

/**
 * @brief Hardware-accelerated 16x16 -> 32-bit unsigned multiply
 */
uint32_t hw_32mul16(uint16_t a, uint16_t b)
{
  if (util_flags & UTIL_FLAGS_IS_IRQ) {
    save_math_registers();
  }
  else {
    util_flags |= UTIL_FLAGS_MULT_IN_PROGRESS;
  }

  MATH.multina32 = (uint32_t)a;
  MATH.multinb32 = (uint32_t)b;
  uint32_t result = MATH.multout32;

  if (!(util_flags & UTIL_FLAGS_IS_IRQ)) {
    util_flags &= ~UTIL_FLAGS_MULT_IN_PROGRESS;
  }

  return result;
}

/**
 * @brief Hardware-accelerated 32x32 -> 16-bit unsigned division
 */
uint32_t hw_16div32(uint32_t a, uint32_t b)
{
  if (util_flags & UTIL_FLAGS_IS_IRQ) {
    save_math_registers();
  }
  else {
    util_flags |= UTIL_FLAGS_DIV_IN_PROGRESS;
  }

  MATH.multina32 = (uint32_t)a;
  MATH.multinb32 = (uint32_t)b;
  while (MATHBUSY & 0x80) continue;
  uint16_t result = MATH.divout_whole16;

  if (!(util_flags & UTIL_FLAGS_IS_IRQ)) {
    util_flags &= ~UTIL_FLAGS_DIV_IN_PROGRESS;
  }

  return result;
}

static void save_math_registers(void)
{
  if (!(util_flags & UTIL_FLAGS_MATH_REGISTERS_SAVED)) {
    if (util_flags & (UTIL_FLAGS_MULT_IN_PROGRESS | UTIL_FLAGS_DIV_IN_PROGRESS)) {
      save_multina = *(uint32_t *)0xd770; //MATH.multina32;
      save_multinb = *(uint32_t *)0xd774; //MATH.multinb32;
      util_flags |= UTIL_FLAGS_MATH_REGISTERS_SAVED;
    }
  }
}

void restore_math_registers(void)
{
  if (util_flags & UTIL_FLAGS_MATH_REGISTERS_SAVED) {
    MATH.multina32 = save_multina;
    MATH.multinb32 = save_multinb;
    util_flags &= ~UTIL_FLAGS_MATH_REGISTERS_SAVED;

    if (util_flags & UTIL_FLAGS_DIV_IN_PROGRESS) {
      while (MATHBUSY & 0x80) continue;
    }
  }
}
#endif // C65
