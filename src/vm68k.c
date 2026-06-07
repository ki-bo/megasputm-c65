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
#include "dma.h"
#include "error.h"
#include "io.h"
#include "map.h"
#include "memory.h"
#include "sound_mod.h"
#include "util.h"

// defines
#define DMACON 0xdff096
#define DMAAUD 0xdff0a0
#define AUDLC  0
#define AUDLEN 4
#define AUDPER 6
#define AUDVOL 8

#define UNBANKED_PTR(ptr) ((void __far *)((uint32_t)(ptr) - 0x2000UL + SOUND_SECTION))

// private function prototypes
static void execute_opcode(void);
static void unsupported_src_ea(void);
static void unsupported_dst_ea(void);
static void dump_regs(void);
static uint16_t read_be16(void);
static uint32_t read_be32(void);
static void write_be(uint8_t size, uint32_t addr, uint32_t val);
static void parse_ea(void);
static uint32_t read_ea(uint8_t size);
static void write_ea(uint8_t size, uint32_t val);
static void write_to_address(uint8_t size, uint32_t addr, uint32_t val);
static void map_sound_res(uint8_t page);

// type definitions

enum {
  CPU_FLAGS_C = 1,
  CPU_FLAGS_V = 2,
  CPU_FLAGS_Z = 4,
  CPU_FLAGS_N = 8
};

struct ea {
  uint8_t src_mode;
  uint8_t src_reg;
  uint8_t dst_mode;
  uint8_t dst_reg;
};

union be {
  uint8_t b[4];
  uint16_t w[2];
  uint32_t l;
};

struct vm68k_state {
  uint8_t         cpu_flags;
  uint16_t        opcode;
  uint8_t        *pc;
  struct ea       ea;
  union be        be;
  uint8_t         exit_subroutine;
  uint8_t __huge *a[4];
  uint32_t        d[8];
  uint8_t        *return_address; // used for flat subroutine calling, no nesting of sub-routines supported
};

// zero page bss

#pragma clang section bss="zzpage"
struct vm68k_state __attribute__((zpage)) vm68k_state;

// private sound_mod bss

#pragma clang section bss="bss_sound_mod"

static struct vm68k_state vm68k_saved_state;
static volatile uint8_t vm_running;
static dmalist_t dmalist_save_vm68k_state;
static dmalist_t dmalist_restore_vm68k_state;

// init functions

#pragma clang section text="code_init" rodata="cdata_init" data="data_init" bss="bss_init"

void vm68k_init(void)
{
   dmalist_save_vm68k_state = (dmalist_t) {
    .command  = DMA_CMD_COPY,
    .count    = sizeof(vm68k_state),
    .src_addr = LSB16(&vm68k_state),
    .src_bank = 0x00,
    .dst_addr = LSB16(UNBANKED_PTR(&vm68k_saved_state)),
    .dst_bank = BANK(UNBANKED_PTR(&vm68k_saved_state)),
  };

   dmalist_restore_vm68k_state = (dmalist_t) {
    .command  = DMA_CMD_COPY,
    .count    = sizeof(vm68k_state),
    .src_addr = LSB16(UNBANKED_PTR(&vm68k_saved_state)),
    .src_bank = BANK(UNBANKED_PTR(&vm68k_saved_state)),
    .dst_addr = LSB16(&vm68k_state),
    .dst_bank = 0x00,
  };
}

// public code_sound_mod functions

#pragma clang section text="code_sound_mod" data="data_sound_mod" rodata="cdata_sound_mod" bss="bss_sound_mod"

uint8_t vm68k_run(struct sound_slot *slot)
{
  map_sound_res(slot->res_slot);

  // if we are outside the irq, we flag we are using the global vm state so the irq knows whether it
  // has to save/restore that state in case it interrupts our routine
  if (!(util_flags & UTIL_FLAGS_IS_IRQ)) {
    vm_running = 1;
  }
  else if (vm_running) {
    POKE(0xd020, 3);
    dma_trigger(&dmalist_save_vm68k_state);
  }

  // sound code always starts at offset 0xa
  vm68k_state.pc = NEAR_U8_PTR(RES_MAPPED + 0xa);

  // parameter passing to emulated sub-routine
  vm68k_state.d[0] = slot->flags & 0x1f;
  vm68k_state.a[0] = HUGE_U8_PTR(slot->priv_data);
  vm68k_state.a[1] = HUGE_U8_PTR(slot->sample_data);

  vm68k_state.exit_subroutine = 0;

  while (!vm68k_state.exit_subroutine) {
    vm68k_state.opcode = read_be16();
    // debug_out("op: %x", vm68k_state.opcode);
    execute_opcode();
    // dump_regs();
  }

  uint8_t result = (vm68k_state.cpu_flags & CPU_FLAGS_C) != 0;

  if (!(util_flags & UTIL_FLAGS_IS_IRQ)) {
    vm_running = 0;
  }
  else if (vm_running) {
    POKE(0xd020, 0);
    dma_trigger(&dmalist_restore_vm68k_state);
  }

  return result;
}

// private function definitions

static void unsupported_src_ea(void)
{
  debug_out(" vm68k_state.opcode=%x, src_reg=%x, src_mode=%x", vm68k_state.opcode, vm68k_state.ea.src_reg, vm68k_state.ea.src_mode); 
  fatal_error(ERR_UNIMPLEMENTED_EA_SRC);
}

static void unsupported_dst_ea(void)
{
  debug_out(" vm68k_state.opcode=%x, dst_reg=%x, dst_mode=%x", vm68k_state.opcode, vm68k_state.ea.dst_reg, vm68k_state.ea.dst_mode); 
  fatal_error(ERR_UNIMPLEMENTED_EA_DST);
}

static void dump_regs(void)
{
  debug_msg("CVZN");
  debug_out("%u%u%u%u", (vm68k_state.cpu_flags & CPU_FLAGS_C) != 0, (vm68k_state.cpu_flags & CPU_FLAGS_V) != 0, (vm68k_state.cpu_flags & CPU_FLAGS_Z) != 0, (vm68k_state.cpu_flags & CPU_FLAGS_N) != 0);
  for (uint8_t i = 0; i < 4; ++i) {
    // Not working due to compiler bug in Calypsi 5.17.1
    // debug_out2("  d[%u] = %lx", i, vm68k_state.d[i]);
    uint32_t tmp = vm68k_state.d[i];
    debug_out2("  d[%u] = %lx", i, tmp);
  }
  debug_msg("");
  for (uint8_t i = 0; i < 4; ++i) {
    debug_out2("  a[%u] = %lx", i, (uint32_t)vm68k_state.a[i]);
  }
  debug_msg("");
}

static void execute_opcode(void)
{
  uint16_t operand;

  if (vm68k_state.opcode == 0x0880) {
    // 0x0880: BCLR.B
    // We only support BCLR.B #4,D0 in our engine, used to clear the init bit in the flag byte
    operand = read_be16();
    if (operand != 0x0004) {
      fatal_error(ERR_UNSUPPORTED_68K_OPCODE_VARIANT);
    }
    if (LSB(vm68k_state.d[0]) & 0x10) {
      vm68k_state.cpu_flags &= ~CPU_FLAGS_Z;
    }
    else {
      vm68k_state.cpu_flags |= CPU_FLAGS_Z;
    }
    vm68k_state.d[0] &= ~0x0010;
    return;
  }
  
  if (MSB(vm68k_state.opcode) == 0x67) {
    // 0xxx67: BEQ.B/BEQ.W
    int8_t offset = LSB(vm68k_state.opcode);
    if (offset != 0) {
      if (vm68k_state.cpu_flags & CPU_FLAGS_Z) {
        vm68k_state.pc += I8(offset);
      }
    }
    else {
      fatal_error(ERR_UNSUPPORTED_68K_OPCODE_VARIANT);
    }

    return;
  }

  uint8_t op_hi = MSB(vm68k_state.opcode) & 0xf0;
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

    vm68k_state.cpu_flags = 0;
    if (neg) {
      vm68k_state.cpu_flags |= CPU_FLAGS_N;
    }
    if (!val) {
      vm68k_state.cpu_flags |= CPU_FLAGS_Z;
    }

    return;
  }

  // 0x4xxx: LEA
  if ((MSB(vm68k_state.opcode) & 0xf1) == 0x41) {
    uint8_t a_dst_id = (MSB(vm68k_state.opcode) >> 1) & 7;

    uint8_t op_lo = LSB(vm68k_state.opcode);
    if (op_lo == 0xf9) {
      // load immediate address into a reg
      uint32_t addr = read_be32();
      vm68k_state.a[a_dst_id] = HUGE_U8_PTR(addr);
    }
    else if ((op_lo & 0xf8) == 0xe8) {
      int16_t offset = read_be16();
      uint8_t a_src_id = op_lo & 7;
      vm68k_state.a[a_dst_id] = HUGE_U8_PTR(U32(vm68k_state.a[a_src_id]) + offset);
    }
    else {
      fatal_error(ERR_UNSUPPORTED_68K_OPCODE_VARIANT);
    }

    return;
  }

  // 0xexxx: LSR
  if (op_hi == 0xe0) {
    parse_ea();
    if (vm68k_state.ea.src_mode != 1 || vm68k_state.ea.dst_mode != 0x20) {
      fatal_error(ERR_UNSUPPORTED_68K_OPCODE_VARIANT);
    }
    uint8_t cnt  = vm68k_state.ea.dst_reg;
    uint8_t d_id = vm68k_state.ea.src_reg;
    uint8_t carry = 0;

    uint16_t val = vm68k_state.d[d_id];
    for (uint8_t i = 0; i < cnt; ++i) {
      carry = LSB(val) & 1;
      val >>= 1;
    }
    vm68k_state.d[d_id] = val;

    if (carry) {
      vm68k_state.cpu_flags |= CPU_FLAGS_C;
    }
    else {
      vm68k_state.cpu_flags &= ~CPU_FLAGS_C;
    }
    vm68k_state.cpu_flags &= ~CPU_FLAGS_N;

    return;
  }

  // 0x64xx: BCC.B
  // 0x65xx: BCS.B
  if ((MSB(vm68k_state.opcode) & 0xfe) == 0x64) {
    int8_t offset = 0;
    if (( (MSB(vm68k_state.opcode) & 0x01) &&  (vm68k_state.cpu_flags & CPU_FLAGS_C)) ||
        (!(MSB(vm68k_state.opcode) & 0x01) && !(vm68k_state.cpu_flags & CPU_FLAGS_C)) ) {
      vm68k_state.pc += I8(LSB(vm68k_state.opcode));
    }
    return;
  }

  // 0x5xxx: SUBQ
  if (op_hi == 0x50) {
    parse_ea();
    uint8_t imm  = vm68k_state.ea.dst_reg;
    if (!imm) {
      imm = 8;
    }
    vm68k_state.ea.dst_reg  = vm68k_state.ea.src_reg;
    vm68k_state.ea.dst_mode = vm68k_state.ea.src_mode << 5;
    uint16_t old_val = read_ea(16);
    uint16_t new_val = old_val - imm;
    write_ea(16, new_val);

    vm68k_state.cpu_flags = 0;
    if (new_val & 0x8000) {
      vm68k_state.cpu_flags |= CPU_FLAGS_N;
    }
    if (!new_val) {
      vm68k_state.cpu_flags |= CPU_FLAGS_Z;
    }
    if (old_val < imm) {
      vm68k_state.cpu_flags |= CPU_FLAGS_C;
    }
    if ((MSB(old_val) & ~MSB(new_val)) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_V;
    }

    return;
  }

  // 0x6exx: BGT
  if (MSB(vm68k_state.opcode) == 0x6e) {
    int8_t offset = LSB(vm68k_state.opcode);
    if (offset != 0) {
      // Check for Z==0 and N==V
      uint8_t nv = vm68k_state.cpu_flags & (CPU_FLAGS_N | CPU_FLAGS_V);
      if (!(vm68k_state.cpu_flags & CPU_FLAGS_Z) && (nv == 0 || nv == (CPU_FLAGS_N | CPU_FLAGS_V))) {
        vm68k_state.pc += offset;
      }
    }
    else {
      fatal_error(ERR_UNSUPPORTED_68K_OPCODE_VARIANT);
    }
    return;
  }

  // 0x8x7c: or.w #n, Dx
  if ((vm68k_state.opcode & 0xf1ff) == 0x807c) {
    uint8_t reg_id = MSB(vm68k_state.opcode) >> 1;
    operand = read_be16();
    uint16_t res = vm68k_state.d[reg_id] | operand;
    vm68k_state.d[reg_id] = res;
    // 68000: OR always clears V and C
    vm68k_state.cpu_flags = 0;
    if (res & 0x8000) {
      vm68k_state.cpu_flags |= CPU_FLAGS_N;
    }
    if (!res) {
      vm68k_state.cpu_flags |= CPU_FLAGS_Z;
    }

    return;
  }

  // 0x60xx: BRA
  if (MSB(vm68k_state.opcode) == 0x60) {
    if (LSB(vm68k_state.opcode) != 0) {
      int8_t offset = LSB(vm68k_state.opcode);
      vm68k_state.pc += offset;
    }
    else {
      vm68k_state.pc += I8(read_be16());
    }
    return;
  }

  // 0x6fxx: BLE.B
  if (MSB(vm68k_state.opcode) == 0x6f) {
    int8_t offset = LSB(vm68k_state.opcode);
    if (offset != 0) {
      // Check for Z==1 or N!=V
      uint8_t nv = vm68k_state.cpu_flags & (CPU_FLAGS_N | CPU_FLAGS_V);
      if ((vm68k_state.cpu_flags & CPU_FLAGS_Z) || (nv == CPU_FLAGS_N || nv == CPU_FLAGS_V)) {
        vm68k_state.pc += offset;
      }
    }
    else {
      fatal_error(ERR_UNSUPPORTED_68K_OPCODE_VARIANT);
    }
    return;
  }

  // 0x4axx: TST.W
  if ((vm68k_state.opcode & 0xffc0) == 0x4a40) {
    parse_ea();
    uint16_t result = read_ea(16);
    // 68000: TST always clears V and C
    vm68k_state.cpu_flags = 0;
    if (!result) {
      vm68k_state.cpu_flags |= CPU_FLAGS_Z;
    }
    else if (MSB(result) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_N;
    }

    return;
  }

  // 0x44fc: MOVE.W #n, CCR
  if (vm68k_state.opcode == 0x44fc) {
    operand = read_be16();
    vm68k_state.cpu_flags = LSB(operand);
    return;
  }

 if (vm68k_state.opcode == 0x48e7 || vm68k_state.opcode == 0x4cdf) {
   // 0xe748: 48E7: MOVEM.L
   // 0xdf4c: 4CDF: MOVEM.L
   // Stack push/pull are only used to save/restore registers at beginning/end of the routine
   // We can ignore that -> noop
   // Skip parameter word
    vm68k_state.pc += 2;
    return;
 }
 
  // 0x4e75: RTS
  if (vm68k_state.opcode == 0x4e75) {
    vm68k_state.exit_subroutine = 1;
    return;
  }

  debug_out("unknown vm68k_state.opcode %x", vm68k_state.opcode);
  dump_regs();
  fatal_error(ERR_UNKNOWN_68K_OPCODE);
}

static uint16_t read_be16(void)
{
  vm68k_state.be.b[1] = vm68k_state.pc[0];
  vm68k_state.be.b[0] = vm68k_state.pc[1];

  vm68k_state.pc += 2;

  return vm68k_state.be.w[0];
}

static uint32_t read_be32(void)
{
  vm68k_state.be.b[3] = vm68k_state.pc[0];
  vm68k_state.be.b[2] = vm68k_state.pc[1];
  vm68k_state.be.b[1] = vm68k_state.pc[2];
  vm68k_state.be.b[0] = vm68k_state.pc[3];

  vm68k_state.pc += 4;

  return vm68k_state.be.l;
}

static uint32_t read_be(uint8_t size, uint32_t addr)
{
  uint32_t ret;
  if ((U8(addr >> 8) & 0xf0) == 0xf0 && U8(addr >> 16) == 0xdf) {
    fatal_error(ERR_READ_VM68K_IO_NOT_IMPLEMENTED);
  }
  if (!(addr & 0xffff0000)) {
    addr = U32(UNBANKED_PTR(addr));
  }
  __auto_type p = HUGE_U8_PTR(addr);

  switch (size) {
    case 8:
      ret = *p;
      break;

    case 16:
      vm68k_state.be.b[0] = p[1];
      vm68k_state.be.b[1] = p[0];
      ret = vm68k_state.be.w[0];
      break;

    case 32:
      vm68k_state.be.b[0] = p[3];
      vm68k_state.be.b[1] = p[2];
      vm68k_state.be.b[2] = p[1];
      vm68k_state.be.b[3] = p[0];
      ret = vm68k_state.be.l;
      break;
  }

  return ret;
}

static void write_be(uint8_t size, uint32_t addr, uint32_t val)
{
  if (!(addr & 0xffff0000)) {
    addr = U32(UNBANKED_PTR(addr));
  }
  __auto_type p = HUGE_U8_PTR(addr);

  switch (size) {
    case 8:
      *p = val;
      break;

    case 16:
      vm68k_state.be.w[0] = val;
      p[0] = vm68k_state.be.b[1];
      p[1] = vm68k_state.be.b[0];
      break;

    case 32:
      vm68k_state.be.l = val;
      p[0] = vm68k_state.be.b[3];
      p[1] = vm68k_state.be.b[2];
      p[2] = vm68k_state.be.b[1];
      p[3] = vm68k_state.be.b[0];
      break;
  }
}

static void parse_ea(void)
{
  vm68k_state.ea.src_reg  = LSB(vm68k_state.opcode) & 0x07;
  vm68k_state.ea.src_mode = (LSB(vm68k_state.opcode) >> 3) & 0x07;
  
  uint16_t tmp = vm68k_state.opcode >> 1;
  
  vm68k_state.ea.dst_reg  = MSB(tmp) & 0x07;
  vm68k_state.ea.dst_mode = LSB(tmp) & 0xe0;

}

static uint32_t read_ea(uint8_t size)
{
  uint32_t ret;

  switch (vm68k_state.ea.src_mode) {
    case 0: // 000
      ret = vm68k_state.d[vm68k_state.ea.src_reg];
      if (size == 8) {
        ret &= 0xff;
      }
      else if (size == 16) {
        ret &= 0xffff;
      }
      break;

    case 1: // 001
      if (size == 32) {
        ret = U32(vm68k_state.a[vm68k_state.ea.src_reg]);
        break;
      }

      unsupported_src_ea();

    case 2: // 010
      ret = read_be(size, U32(vm68k_state.a[vm68k_state.ea.src_reg]));
      break;

    case 5: // 101
    {
      int16_t offset = read_be16();
      ret = read_be(size, U32(vm68k_state.a[vm68k_state.ea.src_reg]) + offset);
      break;
    }

    case 7: // 111
      if (vm68k_state.ea.src_reg == 4) {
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
  switch (vm68k_state.ea.dst_mode) {
    case 0x00: // 000
      vm68k_state.d[vm68k_state.ea.dst_reg] = val;
      break;

    case 0x40: // 010
      write_to_address(size, U32(vm68k_state.a[vm68k_state.ea.dst_reg]), val);
      break;

    case 0xa0: // 101
    {
      int16_t offset = read_be16();
      write_to_address(size, U32(vm68k_state.a[vm68k_state.ea.dst_reg] + offset), val);
      break;
    }

    case 0xe0: // 111
      if (vm68k_state.ea.dst_reg == 1 && size == 16) {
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
  write_be(size, addr, val);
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

