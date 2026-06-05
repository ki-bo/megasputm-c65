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

#include "vm68k.h"
#include "error.h"
#include "io.h"
#include "map.h"
#include "memory.h"
#include "sound_mod.h"
#include "util.h"

#define DMACON 0xdff096
#define DMAAUD 0xdff0a0
#define AUDLC  0
#define AUDLEN 4
#define AUDPER 6
#define AUDVOL 8

enum {
  CPU_FLAGS_C = 1,
  CPU_FLAGS_V = 2,
  CPU_FLAGS_Z = 4,
  CPU_FLAGS_N = 8
};

struct {
  uint8_t src_mode;
  uint8_t src_reg;
  uint8_t dst_mode;
  uint8_t dst_reg;
} ea;

#pragma clang section bss="zzpage"
static uint8_t __attribute__((zpage)) cpu_flags;
static uint16_t __attribute__((zpage)) opcode;
static uint8_t * __attribute__((zpage)) pc;
union {
  uint8_t b[4];
  uint16_t w[2];
  uint32_t l;
} __attribute__((zpage)) be;

#pragma clang section text="code_sound_mod" data="data_sound_mod" rodata="cdata_sound_mod" bss="bss_sound_mod"

static uint8_t exit_subroutine;
static uint8_t __huge *a[4];
static uint32_t d[8];
static uint8_t *return_address; // used for flat subroutine calling, no nesting of sub-routines supported

static void execute_opcode(void);
static void unsupported_src_ea(void);
static void unsupported_dst_ea(void);
static void dump_regs(void);
static uint16_t read_be16(void);
static uint32_t read_be32(void);
static void write_be(uint8_t size, uint32_t addr, uint32_t val);
static void write_be_bank0(uint8_t size, uint8_t *p, uint32_t val);
static void parse_ea(void);
static uint32_t read_ea(uint8_t size);
static void write_ea(uint8_t size, uint32_t val);
static void write_to_address(uint8_t size, uint32_t addr, uint32_t val);
static void map_sound_res(uint8_t page);

uint8_t vm68k_run(struct sound_slot *slot)
{
  map_sound_res(slot->res_slot);

  // ound code always starts at offset 0xa
  pc = NEAR_U8_PTR(RES_MAPPED + 0xa);

  // parameter passing to emulated sub-routine
  d[0] = slot->flags & 0x1f;
  a[0] = HUGE_U8_PTR(slot->priv_data);
  a[1] = HUGE_U8_PTR(slot->sample_data);

  exit_subroutine = 0;

  while (!exit_subroutine) {
    opcode = read_be16();
    // debug_out("op: %x", opcode);
    execute_opcode();
    // dump_regs();
  }

  return (cpu_flags & CPU_FLAGS_C) != 0;
}

static void unsupported_src_ea(void)
{
  debug_out(" opcode=%x, src_reg=%x, src_mode=%x", opcode, ea.src_reg, ea.src_mode); 
  fatal_error(ERR_UNIMPLEMENTED_EA_SRC);
}

static void unsupported_dst_ea(void)
{
  debug_out(" opcode=%x, dst_reg=%x, dst_mode=%x", opcode, ea.dst_reg, ea.dst_mode); 
  fatal_error(ERR_UNIMPLEMENTED_EA_DST);
}

static void dump_regs(void)
{
  debug_msg("CVZN");
  debug_out("%u%u%u%u", (cpu_flags & CPU_FLAGS_C) != 0, (cpu_flags & CPU_FLAGS_V) != 0, (cpu_flags & CPU_FLAGS_Z) != 0, (cpu_flags & CPU_FLAGS_N) != 0);
  for (uint8_t i = 0; i < 4; ++i) {
    debug_out2("  d[%u] = %lx", i, d[i]);
  }
  debug_msg("");
  for (uint8_t i = 0; i < 4; ++i) {
    debug_out2("  a[%u] = %lx", i, (uint32_t)a[i]);
  }
  debug_msg("");
}

static void execute_opcode(void)
{
  uint16_t operand;

  if (opcode == 0x48e7 || opcode == 0x4cdf) {
    // 0xe748: 48E7: MOVEM.L
    // 0xdf4c: 4CDF: MOVEM.L
    // Stack push/pull are only used to save/restore registers at beginning/end of the routine
    // We can ignore that -> noop
    // Skip parameter word
     pc += 2;
     return;
  }
  
  if (opcode == 0x0880) {
    // 0x0880: BCLR.B
    // We only support BCLR.B #4,D0 in our engine, used to clear the init bit in the flag byte
    operand = read_be16();
    if (operand != 0x0004) {
      fatal_error(ERR_UNSUPPORTED_68K_OPCODE_VARIANT);
    }
    if (LSB(d[0]) & 0x10) {
      cpu_flags &= ~CPU_FLAGS_Z;
    }
    else {
      cpu_flags |= CPU_FLAGS_Z;
    }
    d[0] &= ~0x0010;
    return;
  }
  
  if (MSB(opcode) == 0x67) {
    // 0xxx67: BEQ.B/BEQ.W
    int8_t offset = LSB(opcode);
    if (offset != 0) {
      if (cpu_flags & CPU_FLAGS_Z) {
        pc += I8(offset);
      }
    }
    else {
      fatal_error(ERR_UNSUPPORTED_68K_OPCODE_VARIANT);
    }

    return;
  }

  uint8_t op_hi = MSB(opcode) & 0xf0;
  if (!op_hi) {
    fatal_error(ERR_UNKNOWN_68K_OPCODE);
  }

  if (op_hi && !(op_hi & 0xc0)) {
    parse_ea();
    uint8_t size;
    switch (op_hi) {
      case 0x10:
        size = 8;
        break;
      case 0x30:
        size = 16;
        break;
      case 0x20:
        size = 32;
        break;
    }

    uint32_t val = read_ea(size);
    write_ea(size, val);

    uint8_t neg;
    if (size == 8) {
      neg = I8(val) < 0;
    }
    else if (size == 16) {
      neg = I16(val) < 0;
    }
    else {
      neg = val < 0;
    }

    if (neg) {
      cpu_flags |= CPU_FLAGS_N;
    }
    else {
      cpu_flags &= ~CPU_FLAGS_N;
    }

    if (val) {
      cpu_flags &= ~CPU_FLAGS_Z;
    }
    else {
      cpu_flags |= CPU_FLAGS_Z;
    }

    cpu_flags &= ~(CPU_FLAGS_C | CPU_FLAGS_V);

    return;
  }

  // 0x4xxx: LEA
  if ((MSB(opcode) & 0xf1) == 0x41) {
    uint8_t a_dst_id = (MSB(opcode) >> 1) & 7;

    uint8_t op_lo = LSB(opcode);
    if (op_lo == 0xf9) {
      // load immediate address into a reg
      uint32_t addr = read_be32();
      a[a_dst_id] = HUGE_U8_PTR(addr);
    }
    else if ((op_lo & 0xf8) == 0xe8) {
      int16_t offset = read_be16();
      uint8_t a_src_id = op_lo & 7;
      a[a_dst_id] = HUGE_U8_PTR(U32(a[a_src_id]) + offset);
    }
    else {
      fatal_error(ERR_UNSUPPORTED_68K_OPCODE_VARIANT);
    }

    return;
  }

  // 0xexxx: LSR
  if (op_hi == 0xe0) {
    parse_ea();
    if (ea.src_mode != 1 || ea.dst_mode != 0x20) {
      fatal_error(ERR_UNSUPPORTED_68K_OPCODE_VARIANT);
    }
    uint8_t cnt  = ea.dst_reg;
    uint8_t d_id = ea.src_reg;
    uint8_t carry = 0;

    uint16_t val = d[d_id];
    for (uint8_t i = 0; i < cnt; ++i) {
      carry = LSB(val) & 1;
      val >>= 1;
    }
    d[d_id] = val;

    if (carry) {
      cpu_flags |= CPU_FLAGS_C;
    }
    else {
      cpu_flags &= ~CPU_FLAGS_C;
    }
    cpu_flags &= ~CPU_FLAGS_N;

    return;
  }

  // 0x64xx: BCC.B
  // 0x65xx: BCS.B
  if ((MSB(opcode) & 0xfe) == 0x64) {
    int8_t offset = 0;
    if (( (MSB(opcode) & 0x01) &&  (cpu_flags & CPU_FLAGS_C)) ||
        (!(MSB(opcode) & 0x01) && !(cpu_flags & CPU_FLAGS_C)) ) {
      pc += I8(LSB(opcode));
    }
    return;
  }

  // 0x5xxx: SUBQ
  if (op_hi == 0x50) {
    parse_ea();
    uint8_t imm  = ea.dst_reg;
    if (!imm) {
      imm = 8;
    }
    ea.dst_reg  = ea.src_reg;
    ea.dst_mode = ea.src_mode << 5;
    uint16_t old_val = read_ea(16);
    uint16_t new_val = old_val - imm;
    write_ea(16, new_val);

    cpu_flags = 0;
    if (new_val & 0x8000) {
      cpu_flags |= CPU_FLAGS_N;
    }
    if (!new_val) {
      cpu_flags |= CPU_FLAGS_Z;
    }
    if (old_val < imm) {
      cpu_flags |= CPU_FLAGS_C;
    }
    if ((MSB(old_val) & ~MSB(new_val)) & 0x80) {
      cpu_flags |= CPU_FLAGS_V;
    }

    return;
  }

  // 0x6exx: BGT
  if (MSB(opcode) == 0x6e) {
    int8_t offset = LSB(opcode);
    if (offset != 0) {
      // Check for Z==0 and N==V
      uint8_t nv = cpu_flags & (CPU_FLAGS_N | CPU_FLAGS_V);
      if (!(cpu_flags & CPU_FLAGS_Z) && (nv == 0 || nv == (CPU_FLAGS_N | CPU_FLAGS_V))) {
        pc += offset;
      }
    }
    else {
      fatal_error(ERR_UNSUPPORTED_68K_OPCODE_VARIANT);
    }
    return;
  }

  // 0x8x7c: or.w #n, Dx
  if ((opcode & 0xf1ff) == 0x807c) {
    uint8_t reg_id = MSB(opcode) >> 1;
    operand = read_be16();
    uint16_t res = d[reg_id] | operand;
    d[reg_id] = res;
    cpu_flags &= ~(CPU_FLAGS_N | CPU_FLAGS_Z);
    if (res & 0x8000) {
      cpu_flags |= CPU_FLAGS_N;
    }
    if (!res) {
      cpu_flags |= CPU_FLAGS_Z;
    }

    return;
  }

  // 0x60xx: BRA
  if (MSB(opcode) == 0x60) {
    if (LSB(opcode) != 0) {
      int8_t offset = LSB(opcode);
      pc += offset;
    }
    else {
      pc += I8(read_be16());
    }
    return;
  }

  // 0x6fxx: BLE.B
  if (MSB(opcode) == 0x6f) {
    int8_t offset = LSB(opcode);
    if (offset != 0) {
      // Check for Z==1 and N!=V
      uint8_t nv = cpu_flags & (CPU_FLAGS_N | CPU_FLAGS_V);
      if ((cpu_flags & CPU_FLAGS_Z) && (nv == CPU_FLAGS_N || nv == CPU_FLAGS_V)) {
        pc += offset;
      }
    }
    else {
      fatal_error(ERR_UNSUPPORTED_68K_OPCODE_VARIANT);
    }
    return;
  }

  // 0x4axx: TST.W
  if ((opcode & 0xffc0) == 0x4a40) {
    parse_ea();
    uint16_t result = read_ea(16);
    cpu_flags &= ~(CPU_FLAGS_N | CPU_FLAGS_Z);
    if (!result) {
      cpu_flags |= CPU_FLAGS_Z;
    }
    else if (MSB(result) & 0x80) {
      cpu_flags |= CPU_FLAGS_N;
    }

    return;
  }

  // 0x44fc: MOVE.W #n, CCR
  if (opcode == 0x44fc) {
    operand = read_be16();
    cpu_flags = LSB(operand);
    return;
  }

  // 0x4e75: RTS
  if (opcode == 0x4e75) {
    exit_subroutine = 1;
    return;
  }

  debug_out("unknown opcode %x", opcode);
  dump_regs();
  fatal_error(ERR_UNKNOWN_68K_OPCODE);
}

static uint16_t read_be16(void)
{
  be.b[1] = pc[0];
  be.b[0] = pc[1];

  pc += 2;

  return be.w[0];
}

static uint32_t read_be32(void)
{
  be.b[3] = pc[0];
  be.b[2] = pc[1];
  be.b[1] = pc[2];
  be.b[0] = pc[3];

  pc += 4;

  return be.l;
}

static uint32_t read_be(uint8_t size, uint32_t addr)
{
  uint32_t ret;
  __auto_type p = HUGE_U8_PTR(addr);

  switch (size) {
    case 8:
      ret = *p;
      break;

    case 16:
      be.b[0] = p[1];
      be.b[1] = p[0];
      ret = be.w[0];
      break;

    case 32:
      be.b[0] = p[3];
      be.b[1] = p[2];
      be.b[2] = p[1];
      be.b[3] = p[0];
      ret = be.l;
      break;
  }

  return ret;
}

static void write_be(uint8_t size, uint32_t addr, uint32_t val)
{
  __auto_type p = HUGE_U8_PTR(addr);

  switch (size) {
    case 8:
      *p = val;
      break;

    case 16:
      be.w[0] = val;
      p[0] = be.b[1];
      p[1] = be.b[0];
      break;

    case 32:
      be.l = val;
      p[0] = be.b[3];
      p[1] = be.b[2];
      p[2] = be.b[1];
      p[3] = be.b[0];
      break;
  }
}

static void write_be_bank0(uint8_t size, uint8_t *p, uint32_t val)
{
  switch (size) {
    case 8:
      *p = val;
      break;

    case 16:
      be.w[0] = val;
      p[0] = be.b[1];
      p[1] = be.b[0];
      break;

    case 32:
      be.l = val;
      p[0] = be.b[3];
      p[1] = be.b[2];
      p[2] = be.b[1];
      p[3] = be.b[0];
      break;
  }
}

static void parse_ea(void)
{
  ea.src_reg  = LSB(opcode) & 0x07;
  ea.src_mode = (LSB(opcode) >> 3) & 0x07;
  
  uint16_t tmp = opcode >> 1;
  
  ea.dst_reg  = MSB(tmp) & 0x07;
  ea.dst_mode = LSB(tmp) & 0xe0;

}

static uint32_t read_ea(uint8_t size)
{
  uint32_t ret;

  switch (ea.src_mode) {
    case 0: // 000
      ret = d[ea.src_reg];
      if (size == 8) {
        ret &= 0xff;
      }
      else if (size == 16) {
        ret &= 0xffff;
      }
      break;

    case 1: // 001
      if (size == 32) {
        ret = U32(a[ea.src_reg]);
        break;
      }

      unsupported_src_ea();

    case 2: // 010
      ret = read_be(size, U32(a[ea.src_reg]));
      break;

    case 5: // 101
    {
      int16_t offset = read_be16();
      ret = read_be(size, U32(a[ea.src_reg]) + offset);
      break;
    }

    case 7: // 111
      if (ea.src_reg == 4) {
        if (size == 16) {
          ret = read_be16();
          break;
        }
        else if (size == 32) {
          ret = read_be32();
          break;
        }
      }

      unsupported_src_ea();

    default:
      unsupported_src_ea();
  }

  return ret;
}

static void write_ea(uint8_t size, uint32_t val)
{
  switch (ea.dst_mode) {
    case 0x00: // 000
      d[ea.dst_reg] = val;
      break;

    case 0x40: // 010
      write_to_address(size, U32(a[ea.dst_reg]), val);
      break;

    case 0xa0: // 101
    {
      int16_t offset = read_be16();
      write_to_address(size, U32(a[ea.dst_reg] + offset), val);
      break;
    }

    case 0xe0: // 111
      if (ea.dst_reg == 1 && size == 16) {
        uint16_t val16 = val;
        uint32_t addr = read_be32();
        write_to_address(size, addr, val16);
        break;
      }

      unsupported_dst_ea();

    default:
      unsupported_dst_ea();
  }
}

static void write_to_address(uint8_t size, uint32_t addr, uint32_t val)
{
  // debug_out("write %lx to addr %lx", val, addr);

  // I/O register DMACON
  if (addr == DMACON) {
    if (size != 16) {
      fatal_error(ERR_UNSUPPORTED_68K_OPCODE_VARIANT);
    }
    uint16_t val16 = val;
    if (val16 & 0x8000) {
      // enable channels
      uint8_t chan_mask = LSB(val16);
      for (uint8_t i = 0; i < 4; ++i, chan_mask >>= 1) {
        if (chan_mask & 1) {
          sound_enable_channel(i,  ADMA_CHLOOP_MASK);
        }
      }
    }
    else {
      // disable channels
      uint8_t chan_mask = LSB(val16);
      for (uint8_t i = 0; i < 4; ++i, chan_mask >>= 1) {
        if (chan_mask & 1) {
          sound_stop_channel(i);
        }
      }
    }

    return;
  }


  if (addr >= DMAAUD) {
    uint8_t reg = addr - DMAAUD;
    uint8_t ch = reg >> 4;
    reg &= 0x0f;
    
    __auto_type dma_ch = &DMA.aud_ch[ch];
    
    switch (reg) {
      case AUDLC:
        if (!(dma_ch->ctrl & ADMA_CHEN_MASK)) {
          // Only set current address if we haven't started playback of the channel, yet
          dma_ch->current_addr.addr16 = LSB16(val);
          dma_ch->current_addr.bank   = BANK(val);
        }
        dma_ch->base_addr.addr16    = LSB16(val);
        dma_ch->base_addr.bank      = BANK(val);
        break;

      case AUDLEN:
        if (val <= 2) {
          // Setting a very short smaple length is effectively used to disable loop.
          // The Amiga did not support non-looping, but MEGA65 does.
          // Let's just disable looping in that case.
          dma_ch->ctrl &= ~ADMA_CHLOOP_MASK;
        }
        else {
          val <<= 1; // convert length from words to samples
          dma_ch->top_addr = dma_ch->base_addr.addr16 + val - 1;
        }
        break;

      case AUDPER:
        dma_ch->freq.lsb16 = sound_freq_to_timer(val);
        dma_ch->freq.msb   = 0;
        break;

      case AUDVOL:
        sound_set_channel_vol(ch, val);
        break;
    }

    return;
  }

  // Regular memory write operation
  if (addr & 0xffff0000) {
    write_be(size, addr, val);
  }
  else {
    write_be_bank0(size, NEAR_U8_PTR(addr), val);
  }
}

static void map_sound_res(uint8_t page)
{
  if (util_flags & UTIL_FLAGS_IS_IRQ) {
    __asm(" lda #0x40\n"
          " ldx #0x21\n"
          " ldz #0x31\n"
          " map\n"
          " eom\n"
          :
          : "Ky" (page)
          : "a", "x", "y", "z");
  }
  else {
    map_ds_resource(page);
  }
}

