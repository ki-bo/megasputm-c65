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

// private function prototypes
static void execute_opcode(void);
static void unsupported_src_ea(void);
static void unsupported_dst_ea(void);
static void dump_regs(void);
static uint16_t read_be16(void);
static uint32_t read_be32(void);
static uint32_t read_ea_memory_address(uint8_t size);
static void write_be(uint8_t size, uint32_t addr, uint32_t val);
static void parse_ea_src(void);
static void parse_ea_dst(void);
static void move_ea_src_to_dst(void);
static uint32_t read_ea(uint8_t size);
static void write_ea(uint8_t size, uint32_t val, uint8_t use_read_address);
static void write_to_address(uint8_t size, uint32_t addr, uint32_t val);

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
  uint32_t        memory_read_addr;
};

// zero page bss

#pragma clang section bss="zzpage"
struct vm68k_state __attribute__((zpage)) vm68k_state;

// private sound_mod bss

#pragma clang section bss="bss_sound_mod"

static uint16_t audlen_latch[4]; // needed to emulate Paula 2-byte silence hack of SCUMM/Amiga
static uint8_t  chan_programmed;
static const uint8_t ch_bit[4] = { 1, 2, 4, 8 };
static struct vm68k_state vm68k_saved_state;
static volatile uint8_t vm_running;
static dmalist_t dmalist_save_vm68k_state;
static dmalist_t dmalist_restore_vm68k_state;

// init functions

#pragma clang section text="code_init" rodata="cdata_init" data="data_init" bss="bss_init"

void vm68k_init(void)
{
  for (uint8_t i = 0; i < 4; ++i) {
    audlen_latch[i] = 2;
  }

  dmalist_save_vm68k_state = (dmalist_t) {
    .command  = DMA_CMD_COPY,
    .count    = sizeof(vm68k_state),
    .src_addr = LSB16(&vm68k_state),
    .src_bank = 0x00,
    .dst_addr = LSB16(&vm68k_saved_state),
    .dst_bank = BANK(&vm68k_saved_state),
  };

   dmalist_restore_vm68k_state = (dmalist_t) {
    .command  = DMA_CMD_COPY,
    .count    = sizeof(vm68k_state),
    .src_addr = LSB16(&vm68k_saved_state),
    .src_bank = BANK(&vm68k_saved_state),
    .dst_addr = LSB16(&vm68k_state),
    .dst_bank = 0x00,
  };
}

// public code_sound_mod functions

#pragma clang section text="code_sound_mod" data="data_sound_mod" rodata="cdata_sound_mod" bss="bss_sound_mod"

uint8_t vm68k_run(struct sound_slot *slot)
{
  uint32_t map_regs_save;
  uint8_t  is_irq = util_flags & UTIL_FLAGS_IS_IRQ;

  if (is_irq) {
    map_regs_save = map_regs.quad;
    map_regs.cs = 0x2140; // force CS_SOUND mapping in irq context
  }

  map_ds_sfx(slot->sfx_slot);

  // if we are outside the irq, we flag we are using the global vm state so the irq knows whether it
  // has to save/restore that state in case it interrupts our routine
  if (!is_irq) {
    vm_running = 1;
  }
  else {
    map_regs.quad = map_regs_save;
    if (vm_running) {
      //POKE(0xd020, 3);
      dma_trigger(&dmalist_save_vm68k_state);
    }
  }

  // sound code always starts at offset 0xa
  vm68k_state.pc = NEAR_U8_PTR(RES_MAPPED + 0xa);

  // parameter passing to emulated sub-routine
  vm68k_state.d[0] = slot->flags & 0x1f;
  if (slot->flags & SOUND_FLAGS_INIT) {
    chan_programmed &= ~(slot->flags & 0x0f);
  }
  vm68k_state.a[0] = HUGE_U8_PTR(slot->priv_data);
  vm68k_state.a[1] = HUGE_U8_PTR(slot->sample_data);

  vm68k_state.exit_subroutine = 0;
  vm68k_state.return_address = NULL;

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
    //POKE(0xd020, 0);
    dma_trigger(&dmalist_restore_vm68k_state);
  }

  return result;
}

// private function definitions

static void unsupported_src_ea(void)
{
  //debug_out(" vm68k_state.opcode=%x, src_reg=%x, src_mode=%x", vm68k_state.opcode, vm68k_state.ea.src_reg, vm68k_state.ea.src_mode); 
  fatal_error(ERR_UNIMPLEMENTED_EA_SRC);
}

static void unsupported_dst_ea(void)
{
  //debug_out(" vm68k_state.opcode=%x, dst_reg=%x, dst_mode=%x", vm68k_state.opcode, vm68k_state.ea.dst_reg, vm68k_state.ea.dst_mode); 
  fatal_error(ERR_UNIMPLEMENTED_EA_DST);
}

static void dump_regs(void)
{
  // debug_msg("CVZN");
  // debug_out("%u%u%u%u", (vm68k_state.cpu_flags & CPU_FLAGS_C) != 0, (vm68k_state.cpu_flags & CPU_FLAGS_V) != 0, (vm68k_state.cpu_flags & CPU_FLAGS_Z) != 0, (vm68k_state.cpu_flags & CPU_FLAGS_N) != 0);
  for (uint8_t i = 0; i < 4; ++i) {
    // Not working due to compiler bug in Calypsi 5.17.1
    // debug_out2("  d[%u] = %lx", i, vm68k_state.d[i]);
    uint32_t tmp = vm68k_state.d[i];
    //debug_out2("  d[%u] = %lx", i, tmp);
  }
  debug_msg("");
  for (uint8_t i = 0; i < 4; ++i) {
    //debug_out2("  a[%u] = %lx", i, (uint32_t)vm68k_state.a[i]);
  }
  //debug_msg("");
}

static void execute_opcode(void)
{
  uint16_t operand;

  uint8_t op_hi = MSB(vm68k_state.opcode) & 0xf0;

  // 0x[1,2,3]xxx: MOVE
  if (op_hi && !(op_hi & 0xc0)) {
    parse_ea_src();
    parse_ea_dst();
    uint8_t size;
    switch (op_hi) {
      case 0x10:
        size = 1;
        break;
      case 0x30:
        size = 2;
        break;
      case 0x20:
        size = 4;
        break;
    }

    uint32_t val = read_ea(size);
    write_ea(size, val, 0);

    // Flags shall not get updated in case dst is An
    if (vm68k_state.ea.dst_mode != 0x20) {
      uint8_t neg;
      if (size == 1) {
        neg = I8(val) < 0;
      }
      else if (size == 2) {
        neg = I16(val) < 0;
      }
      else {
        neg = I32(val) < 0;
      }

      vm68k_state.cpu_flags = 0;
      if (neg) {
        vm68k_state.cpu_flags |= CPU_FLAGS_N;
      }
      if (!val) {
        vm68k_state.cpu_flags |= CPU_FLAGS_Z;
      }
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

  // 0xexxx: LSR.W/LSL.W
  if (op_hi == 0xe0) {
    uint8_t cnt = ((MSB(vm68k_state.opcode) >> 1) - 1) & 7;
    uint8_t d_id = LSB(vm68k_state.opcode) & 7;
    uint8_t carry = 0;
    vm68k_state.cpu_flags = 0;

    uint16_t val = vm68k_state.d[d_id];
    if (MSB(vm68k_state.opcode) & 0x01) {
      // LSL
      val <<= cnt;
      carry = MSB(val) & 0x80;
      val <<= 1;
      if (MSB(val) & 0x80) {
        vm68k_state.cpu_flags |= CPU_FLAGS_N;
      }
    }
    else {
      // LSR
      val >>= cnt;
      carry = LSB(val) & 1;
      val >>= 1;
    }
    vm68k_state.d[d_id] = val;

    if (carry) {
      vm68k_state.cpu_flags |= CPU_FLAGS_C;
    }
    if (!val) {
      vm68k_state.cpu_flags |= CPU_FLAGS_Z;
    }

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

  // 0x5xxx: SUBQ/ADDQ
  if (op_hi == 0x50) {
    uint8_t is_subq = MSB(vm68k_state.opcode) & 0x01; 
    parse_ea_src();
    uint8_t imm  = (MSB(vm68k_state.opcode) & 0x0f) >> 1;
    if (!imm) {
      imm = 8;
    }
    // Handle special case src/dst = An - read 32 bit and apply. No flags are updated in this mode.
    if (vm68k_state.ea.src_mode == 1) {
      uint32_t val32 = U32(vm68k_state.a[vm68k_state.ea.src_reg]);
      vm68k_state.a[vm68k_state.ea.src_reg] = HUGE_U8_PTR(is_subq ? val32 - imm : val32 + imm);
      return;
    }

    // Regular case: addq/subq.w - 16 bit
    uint16_t old_val = read_ea(2);
    uint16_t new_val = is_subq ? old_val - imm : old_val + imm;

    // Update flags
    vm68k_state.cpu_flags = 0;
    if (new_val & 0x8000) {
      vm68k_state.cpu_flags |= CPU_FLAGS_N;
    }
    if (!new_val) {
      vm68k_state.cpu_flags |= CPU_FLAGS_Z;
    }
    
    if (is_subq) {
      // SUBQ
      if (old_val < imm) {
        vm68k_state.cpu_flags |= CPU_FLAGS_C;
      }
      // this simplified V expression works as imm is always a positive number 1-8
      if ((MSB(old_val) & ~MSB(new_val)) & 0x80) {
        vm68k_state.cpu_flags |= CPU_FLAGS_V;
      }
    }
    else {
      // ADDQ
      if (old_val > new_val) {
        vm68k_state.cpu_flags |= CPU_FLAGS_C;
      }
      // this simplified V expression works as imm is always a positive number 1-8
      if (!(MSB(old_val) & 0x80) && (MSB(new_val) & 0x80)) {
        vm68k_state.cpu_flags |= CPU_FLAGS_V;
      }
    }

    move_ea_src_to_dst();
    write_ea(2, new_val, 1);
    return;
  }

  // 0x6exx: BGT
  if (MSB(vm68k_state.opcode) == 0x6e) {
    int8_t offset = LSB(vm68k_state.opcode);
    // Check for Z==0 and N==V
    uint8_t nv = vm68k_state.cpu_flags & (CPU_FLAGS_N | CPU_FLAGS_V);
    uint8_t do_branch = !(vm68k_state.cpu_flags & CPU_FLAGS_Z) && (nv == 0 || nv == (CPU_FLAGS_N | CPU_FLAGS_V));
    if (offset != 0) {
      if (do_branch) {
        vm68k_state.pc += offset;
      }
    }
    else {
      int16_t offset16 = read_be16();
      if (do_branch) {
        vm68k_state.pc += offset16 - 2;
      }
    }
    return;
  }

  // 0x6cxx: BGE
  if (MSB(vm68k_state.opcode) == 0x6c) {
    int8_t offset = LSB(vm68k_state.opcode);
    // Check for N==V
    uint8_t nv = vm68k_state.cpu_flags & (CPU_FLAGS_N | CPU_FLAGS_V);
    uint8_t do_branch = nv == 0 || nv == (CPU_FLAGS_N | CPU_FLAGS_V);
    if (offset != 0) {
      if (do_branch) {
        vm68k_state.pc += offset;
      }
    }
    else {
      int16_t offset16 = read_be16();
      if (do_branch) {
        vm68k_state.pc += offset16 - 2;
      }
    }
    return;
  }

  // 0x8x7c: or.w #n, Dx
  if ((vm68k_state.opcode & 0xf1ff) == 0x807c) {
    uint8_t reg_id = (MSB(vm68k_state.opcode) >> 1) & 7;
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

  // 0x60xx: BRA / 0x61xx: BSR
  if ((MSB(vm68k_state.opcode) & 0xfe) == 0x60) {
    if (LSB(vm68k_state.opcode) != 0) {
      int8_t offset = LSB(vm68k_state.opcode);
      if (MSB(vm68k_state.opcode) & 1) {
        // BSR
        vm68k_state.return_address = vm68k_state.pc;
      }
      vm68k_state.pc += offset;
    }
    else {
      int16_t offset16 = I16(read_be16()) - 2;
      if (MSB(vm68k_state.opcode) & 1) {
        // BSR
        vm68k_state.return_address = vm68k_state.pc;
      }
      vm68k_state.pc += offset16;
    }
    return;
  }

  // 0x6dxx: BLT.B
  if (MSB(vm68k_state.opcode) == 0x6d) {
    int8_t offset = LSB(vm68k_state.opcode);
    if (offset != 0) {
      // Check for N!=V
      uint8_t nv = vm68k_state.cpu_flags & (CPU_FLAGS_N | CPU_FLAGS_V);
      if (nv == CPU_FLAGS_N || nv == CPU_FLAGS_V) {
        vm68k_state.pc += offset;
      }
    }
    else {
      fatal_error(ERR_UNSUPPORTED_68K_OPCODE_VARIANT);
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

  // 9xxx: SUB.W
  if ((vm68k_state.opcode & 0xf0c0) == 0x9040) {
    parse_ea_src();
    uint8_t d_idx = (MSB(vm68k_state.opcode) >> 1) & 7;
    uint16_t src, dst, res;

    if (MSB(vm68k_state.opcode) & 1) {
      // Dn -> <ea>
      src = vm68k_state.d[d_idx];
      dst = read_ea(2);
      res = dst - src;
      move_ea_src_to_dst();
      write_ea(2, res, 1);
    }
    else {
      // <ea> - Dn -> Dn
      src = read_ea(2);
      dst = vm68k_state.d[d_idx];
      res = dst - src;
      vm68k_state.d[d_idx] = res;
    }

    vm68k_state.cpu_flags = 0;
    if (dst < src) {
      vm68k_state.cpu_flags |= CPU_FLAGS_C;
    }
    if (!res) {
      vm68k_state.cpu_flags |= CPU_FLAGS_Z;
    }
    if (MSB(res) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_N;
    }
    if ((MSB(dst) ^ MSB(src)) & ((MSB(res) ^ MSB(dst))) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_V;
    }

    return;
  }

  // 0x044x: SUBI.W
  if ((vm68k_state.opcode & 0xffc0) == 0x0440) {
    uint16_t imm = read_be16();
    parse_ea_src();
    uint16_t dst = read_ea(2);
    uint16_t res = dst - imm;

    vm68k_state.cpu_flags = 0;
    if (dst < imm) {
      vm68k_state.cpu_flags |= CPU_FLAGS_C;
    }
    if (!res) {
      vm68k_state.cpu_flags |= CPU_FLAGS_Z;
    }
    if (MSB(res) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_N;
    }
    if ((MSB(dst) ^ MSB(imm)) & ((MSB(res) ^ MSB(dst))) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_V;
    }

    move_ea_src_to_dst();
    write_ea(2, res, 1);
    return;
  }

  // 0xdxxx: ADD.W src, Dn
  if ((vm68k_state.opcode & 0xf1c0) == 0xd040) {
    parse_ea_src();
    uint16_t src = read_ea(2);
    uint8_t d_idx = (MSB(vm68k_state.opcode) >> 1) & 7;
    uint16_t dst = vm68k_state.d[d_idx];
    uint16_t res = dst + src;
    vm68k_state.d[d_idx] = res;

    vm68k_state.cpu_flags = 0;
    if (res < dst) {
      vm68k_state.cpu_flags |= CPU_FLAGS_C;
    }
    if (!res) {
      vm68k_state.cpu_flags |= CPU_FLAGS_Z;
    }
    if (MSB(res) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_N;
    }
    if (~(MSB(dst) ^ MSB(src)) & ((MSB(res) ^ MSB(dst))) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_V;
    }

    return;
  }

  // 0xd2fc: ADDA.W #n, A1
  if (vm68k_state.opcode == 0xd2fc) {
    int16_t imm = read_be16();
    vm68k_state.a[1] += imm;
    return;
  }

  // 0x06[4,5,6]x: ADDI.W
  if ((vm68k_state.opcode & 0xffc0) == 0x0640) {
    uint16_t imm = read_be16();
    parse_ea_src();
    uint16_t dst = read_ea(2);
    uint16_t res = dst + imm;

    vm68k_state.cpu_flags = 0;
    if (res < dst) {
      vm68k_state.cpu_flags |= CPU_FLAGS_C;
    }
    if (!res) {
      vm68k_state.cpu_flags |= CPU_FLAGS_Z;
    }
    if (MSB(res) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_N;
    }
    if (~(MSB(dst) ^ MSB(imm)) & ((MSB(res) ^ MSB(dst))) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_V;
    }

    move_ea_src_to_dst();
    write_ea(2, res, 1);
    return;
  }

  // 0x024x: ANDI.W
  if ((vm68k_state.opcode & 0xffc0) == 0x0240) {
    uint16_t imm = read_be16();
    parse_ea_src();
    uint16_t dst = read_ea(2);
    uint16_t res = dst & imm;

    vm68k_state.cpu_flags = 0;
    if (!res) {
      vm68k_state.cpu_flags |= CPU_FLAGS_Z;
    }
    if (MSB(res) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_N;
    }

    move_ea_src_to_dst();
    write_ea(2, res, 1);
    return;
  }

  // 0x4axx: TST.W
  if ((vm68k_state.opcode & 0xffc0) == 0x4a40) {
    parse_ea_src();
    uint16_t result = read_ea(2);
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

  // 0x4446: NEG.W D6
  if (vm68k_state.opcode == 0x4446) {
    int16_t src = I16(vm68k_state.d[6]);
    int16_t res = 0 - src;
    vm68k_state.d[6] = res;

    vm68k_state.cpu_flags = 0;
    if (res) {
      vm68k_state.cpu_flags |= CPU_FLAGS_C;
    }
    if (!res) {
      vm68k_state.cpu_flags |= CPU_FLAGS_Z;
    }
    if (MSB(res) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_N;
    }
    if (MSB(src) & MSB(res) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_V;
    }

    return;
  }

  // 0x44fc: MOVE.W #n, CCR
  if (vm68k_state.opcode == 0x44fc) {
    operand = read_be16();
    vm68k_state.cpu_flags = LSB(operand);
    return;
  }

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
        vm68k_state.pc += offset;
      }
    }
    else {
      int16_t offset16 = read_be16();
      if (vm68k_state.cpu_flags & CPU_FLAGS_Z) {
        vm68k_state.pc += offset16 - 2;
      }
    }

    return;
  }

  // 0x66xx: BNE.B
  if (MSB(vm68k_state.opcode) == 0x66) {
    int8_t offset = LSB(vm68k_state.opcode);
    if (offset != 0) {
      // Check for Z==0
      if (!(vm68k_state.cpu_flags & CPU_FLAGS_Z)) {
        vm68k_state.pc += offset;
      }
    }
    else {
      fatal_error(ERR_UNSUPPORTED_68K_OPCODE_VARIANT);
    }
    return;
  }

  // 0x0c40: CMPI.W
  if ((vm68k_state.opcode & 0xffc0) == 0x0c40) {
    // debug_out("CMPI.W %x", U16(vm68k_state.pc));
    parse_ea_src();
    uint16_t imm = read_be16();
    // debug_out("read_be16 imm %x pc=%x", imm, U16(vm68k_state.pc));
    uint16_t dst = read_ea(2);
    vm68k_state.cpu_flags = 0;
    uint16_t diff = dst - imm;
    if (MSB(diff) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_N;
    }
    if (!diff) {
      vm68k_state.cpu_flags |= CPU_FLAGS_Z;
    }
    if ((MSB(dst) ^ MSB(imm)) & (MSB(dst) ^ MSB(diff)) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_V;
    }
    if (imm > dst) {
      vm68k_state.cpu_flags |= CPU_FLAGS_C;
    }
    return;
  }

  // 0xb242: CMP.W D2, D1
  // special version of opcode only used once, thus we just implement that special case here
  if (vm68k_state.opcode == 0xb242) {
    uint16_t dst = vm68k_state.d[1];
    uint16_t src = vm68k_state.d[2];
    uint16_t res = dst - src;

    vm68k_state.cpu_flags = 0;
    if (MSB(res) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_N;
    }
    if (!res) {
      vm68k_state.cpu_flags |= CPU_FLAGS_Z;
    }
    if ((MSB(dst) ^ MSB(src)) & (MSB(dst) ^ MSB(res)) & 0x80) {
      vm68k_state.cpu_flags |= CPU_FLAGS_V;
    }
    if (src > dst) {
      vm68k_state.cpu_flags |= CPU_FLAGS_C;
    }

    return;
  }

  // 0xcxxx: EXG.L
  if ((MSB(vm68k_state.opcode) & 0xf1) == 0xc1) {
    uint8_t r1 = (MSB(vm68k_state.opcode) >> 1) & 7;
    uint8_t r2 = LSB(vm68k_state.opcode) & 7;
    uint8_t mode = LSB(vm68k_state.opcode) & 0xf8;

    uint32_t tmp;
    switch (mode) {
      case 0x40:
        tmp = vm68k_state.d[r1];
        vm68k_state.d[r1] = vm68k_state.d[r2];
        vm68k_state.d[r2] = tmp;
        return;
      case 0x48:
        tmp = U32(vm68k_state.a[r1]);
        vm68k_state.a[r1] = vm68k_state.a[r2];
        vm68k_state.a[r2] = HUGE_U8_PTR(tmp);
        return;
      case 0x88:
        tmp = vm68k_state.d[r1];
        vm68k_state.d[r1] = U32(vm68k_state.a[r2]);
        vm68k_state.a[r2] = HUGE_U8_PTR(tmp);
        return;
    }

    // If none of the modes was found, then this was not an EXG.L opcode, so continue checking for other opcodes and don't return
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
    if (vm68k_state.return_address) {
      vm68k_state.pc = vm68k_state.return_address;
      vm68k_state.return_address = NULL;
    }
    else {
      vm68k_state.exit_subroutine = 1;
    }
    return;
  }

  //debug_out("unknown opcode %x", vm68k_state.opcode);
  //dump_regs();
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

static uint32_t read_ea_memory_address(uint8_t size)
{
  uint32_t ret;
  __auto_type addr = vm68k_state.memory_read_addr;
  if ((U8(addr >> 8) & 0xf0) == 0xf0 && U8(addr >> 16) == 0xdf) {
    fatal_error(ERR_READ_VM68K_IO_NOT_IMPLEMENTED);
  }
  __auto_type p = HUGE_U8_PTR(addr);

  switch (size) {
    case 1:
      ret = *p;
      break;

    case 2:
      vm68k_state.be.b[0] = p[1];
      vm68k_state.be.b[1] = p[0];
      ret = vm68k_state.be.w[0];
      break;

    case 4:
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
  __auto_type p = HUGE_U8_PTR(addr);

  switch (size) {
    case 1:
      *p = val;
      break;

    case 2:
      vm68k_state.be.w[0] = val;
      p[0] = vm68k_state.be.b[1];
      p[1] = vm68k_state.be.b[0];
      break;

    case 4:
      vm68k_state.be.l = val;
      p[0] = vm68k_state.be.b[3];
      p[1] = vm68k_state.be.b[2];
      p[2] = vm68k_state.be.b[1];
      p[3] = vm68k_state.be.b[0];
      break;
  }
}

static void parse_ea_src(void)
{
  vm68k_state.ea.src_reg  = LSB(vm68k_state.opcode) & 0x07;
  vm68k_state.ea.src_mode = (LSB(vm68k_state.opcode) >> 3) & 0x07;
}

static void parse_ea_dst(void)
{
  uint16_t tmp = vm68k_state.opcode >> 1;
  
  vm68k_state.ea.dst_reg  = MSB(tmp) & 0x07;
  vm68k_state.ea.dst_mode = LSB(tmp) & 0xe0;
}

static void move_ea_src_to_dst(void)
{
  vm68k_state.ea.dst_reg  = vm68k_state.ea.src_reg;
  vm68k_state.ea.dst_mode = vm68k_state.ea.src_mode << 5;
}

static uint32_t read_ea(uint8_t size)
{
  uint32_t ret;

  switch (vm68k_state.ea.src_mode) {
    case 0: // 000 Dn
      ret = vm68k_state.d[vm68k_state.ea.src_reg];
      if (size == 1) {
        ret &= 0xff;
      }
      else if (size == 2) {
        ret &= 0xffff;
      }
      break;

    case 1: // 001 An
      if (size == 4) {
        ret = U32(vm68k_state.a[vm68k_state.ea.src_reg]);
        break;
      }

      unsupported_src_ea();

    case 2: // 010 (An)
    case 3: // 011 (An)+
      vm68k_state.memory_read_addr = U32(vm68k_state.a[vm68k_state.ea.src_reg]);
      ret = read_ea_memory_address(size);
      if (vm68k_state.ea.src_mode == 3) {
        vm68k_state.a[vm68k_state.ea.src_reg] += size;
      }
      break;

    case 5: // 101 d16(An)
    {
      // debug_msg("read_be16 d16(An)");
      int16_t offset = read_be16();
      vm68k_state.memory_read_addr = U32(vm68k_state.a[vm68k_state.ea.src_reg]) + offset;
      ret = read_ea_memory_address(size);
      break;
    }

    case 6: // 110 d8(An, Xn)
    {
      uint16_t ext = read_be16();
      uint8_t reg_id = MSB(ext) >> 4;
      if (reg_id & 8) {
        unsupported_src_ea();
      }
      int32_t index = (MSB(ext) & 0x08) ? I32(vm68k_state.d[reg_id]) : I16(vm68k_state.d[reg_id]);
      index += I8(ext);
      vm68k_state.memory_read_addr = U32(vm68k_state.a[vm68k_state.ea.src_reg]) + index;
      ret = read_ea_memory_address(size);
      break;
    }

    case 7: // 111 100 #imm.w / #imm.l
      if (vm68k_state.ea.src_reg == 4) {
        if (size == 2) {
          ret = read_be16();
          break;
        }
        else if (size == 4) {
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

static void write_ea(uint8_t size, uint32_t val, uint8_t use_read_address)
{
  switch (vm68k_state.ea.dst_mode) {
    case 0x00: // 000 Dn
      vm68k_state.d[vm68k_state.ea.dst_reg] = val;
      break;

    case 0x20: // 001 An
      // other sizes than 4 (long) would require handling of sign extension and such, but not needed for our use case
      if (size != 4) {
        unsupported_dst_ea();
      }
      vm68k_state.a[vm68k_state.ea.dst_reg] = HUGE_U8_PTR(val);
      break;

    case 0x40: // 010 (An)
    case 0x60: // 011 (An)+
      write_to_address(size, U32(vm68k_state.a[vm68k_state.ea.dst_reg]), val);
      if (vm68k_state.ea.dst_mode == 0x60) {
        vm68k_state.a[vm68k_state.ea.dst_reg] += size;
      }
      break;

    case 0xa0: // 101 d16(An)
    {
      uint32_t addr = use_read_address ? vm68k_state.memory_read_addr
                                       : U32(vm68k_state.a[vm68k_state.ea.dst_reg] + I16(read_be16()));
      write_to_address(size, addr, val);
      break;
    }

    case 0xe0: // 111 001 abs.l
      if (vm68k_state.ea.dst_reg == 1) {
        uint32_t addr = use_read_address ? vm68k_state.memory_read_addr : read_be32();
        write_to_address(size, addr, val);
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
    if (size != 2) {
      fatal_error(ERR_UNSUPPORTED_68K_OPCODE_VARIANT);
    }
    uint16_t val16 = val;
    if (val16 & 0x8000) {
      // enable channels
      uint8_t chan_mask = LSB(val16);
      for (uint8_t i = 0; i < 4; ++i, chan_mask >>= 1) {
        if (chan_mask & 1) {
          if (!(chan_programmed & (1 << i))) {
            continue;
          }
          // we re-enable audio again each time a channel is enabled, because the user could enter the FREEZER at any time which will always
          // disable audio DMA again...
          DMA.aud_ctrl |= 0x90;
          __auto_type dma_ch = &DMA.aud_ch[i];
          if (!(dma_ch->ctrl & ADMA_CHEN_MASK)) {
            // channel was disabled before, reset size with latched length
            dma_ch->current_addr = dma_ch->base_addr;
            dma_ch->top_addr     = dma_ch->base_addr.addr16 + audlen_latch[i];
          }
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
        chan_programmed |= ch_bit[ch];
        if (!(dma_ch->ctrl & ADMA_CHEN_MASK)) {
          // Only set current address if we haven't started playback of the channel, yet
          dma_ch->current_addr.addr16 = LSB16(val);
          dma_ch->current_addr.bank   = BANK(val);
        }
        dma_ch->base_addr.addr16    = LSB16(val);
        dma_ch->base_addr.bank      = BANK(val);
        break;

      case AUDLEN:
        chan_programmed |= ch_bit[ch];
        audlen_latch[ch] = LSB16(val) << 1; // remember the length in latch variable and convert words to bytes

        if (val <= 2) {
          // Setting a very short smaple length is effectively used to disable loop.
          // The Amiga did not support non-looping, but MEGA65 does.
          // Let's just disable looping in that case.
          dma_ch->ctrl &= ~ADMA_CHLOOP_MASK;
        }
        else {
          val <<= 1; // convert length from words to samples
          uint16_t new_top_addr = dma_ch->base_addr.addr16 + val;
          if (!(dma_ch->ctrl & ADMA_CHLOOP_MASK) || dma_ch->top_addr != new_top_addr) {
            // setting AUDLEN > 2 on Amiga will actually retrigger the sample due to the automatic looping
            // do the same on the MEGA65 variant by manually restarting the sample if looping is off or top address
            // is changing -> we don't do that if looping is already on and top address is kept the same
            dma_ch->top_addr = new_top_addr;
            dma_ch->ctrl = 0;
            dma_ch->current_addr = dma_ch->base_addr;
            dma_ch->ctrl = ADMA_CHEN_MASK | ADMA_SBITS_8 | ADMA_CHLOOP_MASK;
          }
        }
        break;

      case AUDPER:
        if (val < 113) {
          // clamping to the minimum that also would be playable by Paula on Amiga
          val = 113;
        }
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

