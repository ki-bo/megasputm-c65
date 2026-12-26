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

		.rtmodel cpu, "*"

		.section zzpage,bss
		.extern map_regs
		.extern _Zp
		.extern room_res_slot

		.section code, noreorder

		.public map_cs_main_priv
map_cs_main_priv:
		pha
		lda #0xa0
		ldx #0x20
		bra apply_map_cs

		.public map_cs_diskio
map_cs_diskio:
		pha
		lda #0x00
		ldx #0x21
		bra apply_map_cs

		.public map_cs_gfx
map_cs_gfx:
		pha
		lda #0x20
		ldx #0x21
		bra apply_map_cs

		.public map_cs_gfx2
map_cs_gfx2:
		pha
		lda #0xe0
		ldx #0x20
		bra apply_map_cs

#ifdef C65
		.public map_cs_actor			// the cel unit's bank, chip $18000
map_cs_actor:
		pha
		lda #0x60
		ldx #0x21
		bra apply_map_cs


		.public map_cs_actor2			// the cel decoder's bank, chip $1a000
map_cs_actor2:
		pha
		lda #0x80
		ldx #0x21
		bra apply_map_cs

		.section bank_rec_help
help_map:	.equ .sectionStart bank_rec_help - 0x2000 + 0x200000	// the offset; bit 21: map block 1
		.section code, noreorder
		.public map_cs_gfx_helpscreen		// the help screen in the REC (gfx_help.c)
		.require gfx_helpscreen			// else the test images have no such section
map_cs_gfx_helpscreen:
		pha
		lda #.byte1 help_map
		ldx #.byte2 help_map
		bra apply_map_cs

;;; void cel_get_far(uint8_t width, uint8_t height, uint16_t card, uint16_t offset, uint8_t mirror);
;;; void cel_drop_far(void);   gfx_actor.c (bank $18000) calls the decoder bank (gfx_cel.c); returns with $18000 mapped.
;;; Arguments (A, _Zp) are not touched by the map; the result is cel_get_addr (zdata).
		.public cel_get_far, cel_drop_far
		.extern cel_get, cel_drop_tables
cel_get_far:
		jsr map_cs_actor2
		jsr cel_get
		jmp map_cs_actor
cel_drop_far:
		jsr map_cs_actor2
		jsr cel_drop_tables
		jmp map_cs_actor
;;; uint8_t pose_get_far(uint8_t local_id, uint8_t width, uint8_t height);   as above; the result in A is not touched by the map.
		.public pose_get_far
		.extern pose_get
pose_get_far:
		jsr map_cs_actor2
		jsr pose_get
		jmp map_cs_actor

;;; void light_draw_far(uint8_t whole);
;;; void light_restore_far(uint8_t col0, uint8_t col1, uint8_t row0, uint8_t row1);   gfx_picture.c calls gfx_light.c, as above.
;;; void gfx2_update_flashlight(void);   from the main loop, no code bank mapped before and after.
		.public light_draw_far, light_restore_far, gfx2_update_flashlight
		.extern light_draw, light_restore, light_follow_cursor
light_draw_far:
		jsr map_cs_actor2
		jsr light_draw
		jmp map_cs_actor
light_restore_far:
		jsr map_cs_actor2
		jsr light_restore
		jmp map_cs_actor
gfx2_update_flashlight:
		jsr map_cs_actor2
		jsr light_follow_cursor
		jmp unmap_cs
#endif
		.public map_cs_sound
map_cs_sound:
		pha
		lda #0x40
		ldx #0x21
		bra apply_map_cs

		.public unmap_cs
unmap_cs:
		pha
		lda #0x00
		tax
		bra apply_map_cs

		.public unmap_ds
unmap_ds:
		ldy #0x00
		ldz #0x00
		bra apply_map_ds

		.public unmap_all
unmap_all:
		pha
		lda #0x00
		tax
		tay
		taz
		bra apply_map_cs



apply_map_cs:
		sta zp:map_regs
		stx zp:map_regs + 1
		ldy zp:map_regs + 2
		ldz map_regs + 3
		map
		eom
		pla
		rts

apply_map_ds:
		pha
		lda zp:map_regs
		ldx zp:map_regs + 1
		sty zp:map_regs + 2
		stz map_regs + 3
		map
		eom
		pla
		rts

#ifdef C65
		.public map_cs_save			// the save disk's bank, chip $1e000
map_cs_save:
		pha
		lda #0xc0
		ldx #0x21
		bra apply_map_cs

;;; void save_drive_open_far(uint8_t keep_sides);   uint8_t save_drive_read_far(uint8_t track, uint8_t sector);
;;; void save_drive_close_far(void);   uint8_t save_drive_write_far(uint8_t track, uint8_t sector);
;;; void save_drive_ask_far(uint8_t text);   uint8_t save_drive_change_far(void);
;;; c65/save_disk.c calls diskio.c, as above. The result in A is not touched by the map.
		.public save_drive_open_far, save_drive_close_far, save_drive_read_far, save_drive_write_far
		.public save_drive_ask_far, save_drive_change_far
		.extern save_drive_open, save_drive_close, save_drive_read, save_drive_write, save_drive_ask, save_drive_change
save_drive_open_far:
		jsr map_cs_diskio
		jsr save_drive_open
		jmp map_cs_save
save_drive_close_far:
		jsr map_cs_diskio
		jsr save_drive_close
		jmp map_cs_save
save_drive_read_far:
		jsr map_cs_diskio
		jsr save_drive_read
		jmp map_cs_save
save_drive_write_far:
		jsr map_cs_diskio
		jsr save_drive_write
		jmp map_cs_save
save_drive_ask_far:
		jsr map_cs_diskio
		jsr save_drive_ask
		jmp map_cs_save
save_drive_change_far:
		jsr map_cs_diskio
		jsr save_drive_change
		jmp map_cs_save
#endif
		.public map_auto_restore_cs
map_auto_restore_cs:
		plx
		stx zp:map_regs + 1
		ply
		pha
		tya
		sta zp:map_regs
		ldy zp:map_regs + 2
		ldz map_regs + 3
		map
		eom
		pla
		rts

		.public map_auto_restore_ds
map_auto_restore_ds:
		plz
		stz zp:map_regs + 3
		ply
		sty zp:map_regs + 2
		pha
		lda zp:map_regs
		ldx zp:map_regs + 1
		map
		eom
		pla
		rts

		.public map_restore_cs
map_restore_cs:
		sta zp:map_regs
		stx zp:map_regs + 1
		ldy zp:map_regs + 2
		ldz map_regs + 3
		map
		eom
		rts

		.public map_restore_ds
map_restore_ds:
		lda zp:map_regs
		ldx zp:map_regs + 1
		sty zp:map_regs + 2
		stz zp:map_regs + 3
		map
		eom
		rts

#ifdef C65
		// The heap is in the REC: flat address 0x18000 + n is REC card offset n, CPU
		// 0x80000 + n (half 0). The upper MAP offset is 0x78000 + n (window 0x8000): bits 19-8 = 0x780 + page.
		// uint8_t *map_ds_ptr(void __huge *ptr);   (the flat pointer is a heap address 0x18000-0x27fff)
		.public map_ds_ptr
map_ds_ptr:
		lda zp:_Zp+1
		tay				// offset bits 15-8 = address bits 15-8 (0x600 + 0x180 + page: 0x600 is bits 19-16 = 6)
		sty zp:map_regs+2
		lda zp:_Zp+2
		clc
		adc #0x36
		taz
		stz zp:map_regs+3
		lda #0x80
		sta zp:_Zp+1
		lda zp:map_regs
		ldx zp:map_regs+1
		map
		eom
		rts

		// void map_ds_resource(uint8_t res_page);
		.public map_ds_resource
map_ds_resource:
		clc
		adc #0x80			// offset bits 15-8 = 0x80 + page, carry into bits 19-16 (0x7 or 0x8)
		tay
		sty zp:map_regs+2
		lda #0x37
		adc #0
		taz
		stz zp:map_regs+3
		ldx zp:map_regs+1
		lda zp:map_regs
		map
		eom
		rts
#else
		// uint8_t *map_ds_ptr(void __huge *ptr);
		.public map_ds_ptr
		// map_regs.ds = 0x3000 - 0x80 + (uint16_t)((uint32_t)ptr / 256);
  		// apply_map();
  		// return (uint8_t *)RES_MAPPED + (uint8_t)ptr;
map_ds_ptr:
		lda #0x80
		tax
		clc
		adc zp:_Zp+1
		stx zp:_Zp+1
		tay
		sty zp:map_regs+2
		lda zp:_Zp+2
		adc #0x2f
		taz
		stz zp:map_regs+3
		lda zp:map_regs
		ldx zp:map_regs+1
		map
		eom
		rts

		// void map_ds_resource(uint8_t res_page);
		.public map_ds_resource
		// // map offset: RESOURCE_MEMORY + page*256 - 0x8000
		// map_regs.ds = 0x3000 + (RESOURCE_BASE / 256) + res_page - 0x80;
		// apply_map();
map_ds_resource:
		tay
		sty zp:map_regs+2
		ldz #0x31
		stz zp:map_regs+3
		ldx zp:map_regs+1
		lda zp:map_regs
		map
		eom
		rts
#endif

		// void map_ds_sfx(uint8_t sfx_slot_id);
		.public map_ds_sfx
		// map offsets: 
		//   MOD_SFX0 - 0x8000 = 4c200
		//   MOD_SFX1 - 0x8000 = 50100
		//   MOD_SFX2 - 0x8000 = 54000
sfx_map_table_y:
		.byte 0xc2, 0x01, 0x40
sfx_map_table_z:
		.byte 0x34, 0x35, 0x35

map_ds_sfx:
		tax
		ldy sfx_map_table_y, x
		sty zp:map_regs+2
		ldz sfx_map_table_z, x
		stz zp:map_regs+3
		ldx zp:map_regs+1
		lda zp:map_regs
		map
		eom
		rts

		// uint8_t *map_ds_room_offset(uint16_t room_offset);
		.public map_ds_room_offset
map_ds_room_offset:
		// uint8_t res_slot = room_res_slot + MSB(room_offset);
		// uint8_t new_offset = LSB(room_offset);
		// map_ds_resource(res_slot);
		// return NEAR_U8_PTR(RES_MAPPED + new_offset);
		lda zp:_Zp+1
		clc
		adc room_res_slot
#ifdef C65
		clc
		adc #0x80			// the heap is in the REC (see map_ds_resource)
		tay
		sty zp:map_regs+2
		lda #0x37
		adc #0
		taz
		stz zp:map_regs+3
#else
		tay
		sty zp:map_regs+2
		ldz #0x31
		stz zp:map_regs+3
#endif
		lda zp:map_regs
		ldx zp:map_regs+1
		map
		eom
		lda #0x80
		sta zp:_Zp+1
		rts

#ifndef C65
		// maps 0xff82000 (within colram) to CS (0x2000)
		.public map_cs_gfx_helpscreen
map_cs_gfx_helpscreen:
		lda #0xff		// set MAP MB part to FF for MAP LO
		ldx #0x0f
		ldy #0x00
		ldz #0x0f
		map
		lda #0x00
		ldx #0x28
		ldy #0
		ldz #0
		map
		rts

		.public unmap_cs_gfx_helpscreen
unmap_cs_gfx_helpscreen:
		lda #0x00		// set MAP MB part to FF for MAP LO
		ldx #0x0f
		tay
		ldz #0x0f
		map
		tax
		taz
		map
		eom
		rts
#endif
