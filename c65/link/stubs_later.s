;;; Stubs of the units that are not written yet (c65/Makefile, make full): what the engine links against until they exist.
;;; Test and size reports only, not part of the game: every routine is an RTS (a returned value is undefined),
;;; except c64_sound_is_playing (0) and hw_mul16 (software).

		.rtmodel	cpu, "*"
		.extern		_Zp

		.section	zdata,bss
		.public		num_objects_drawn
num_objects_drawn: .space	1

		.section	code, noreorder

;;; display and gfx
		.public		gfx2_update_flashlight
gfx2_update_flashlight:
		.public		gfx_disable_flashlight
gfx_disable_flashlight:
		.public		gfx_enable_flashlight
gfx_enable_flashlight:
		.public		gfx_helpscreen
gfx_helpscreen:
		.public		gfx_start
gfx_start:
		rts

;;; SID
		.public		c64_get_music_timer
c64_get_music_timer:
		.public		c64_mute_sounds
c64_mute_sounds:
		.public		c64_sound_handle_play_triggers
c64_sound_handle_play_triggers:
		.public		c64_sound_init
c64_sound_init:
		.public		c64_sound_update
c64_sound_update:
		.public		c64_start_sound
c64_start_sound:
		.public		c64_stop_all_sounds
c64_stop_all_sounds:
		.public		c64_stop_music
c64_stop_music:
		.public		c64_stop_sound
c64_stop_sound:
		rts

;;; uint8_t c64_sound_is_playing(uint8_t sound_id, uint8_t flags): 0, not playing (scripts wait for the end of a sound,
;;; as the intro's last scene for its music).  Uses: A.
		.public		c64_sound_is_playing
c64_sound_is_playing:
		lda		#0
		rts

;;; diskio on the F011: the writer of savegames (diskio_open_for_writing ...) is later
		.public		diskio_close_for_writing
diskio_close_for_writing:
		.public		diskio_open_for_writing
diskio_open_for_writing:
		.public		diskio_write
diskio_write:
		rts
;;; uint16_t hw_mul16(uint16_t a, uint16_t b): a in _Zp[0-1], b in _Zp[2-3], low 16 bits of a * b in _Zp[0-1]
;;; (replaces the MEGA65 maths unit, util.c).  Software shift-add.  Uses: A, X, _Zp 0-3.
		.public		hw_mul16
hw_mul16:	lda		#0
		sta		mul_lo
		sta		mul_hi
		ldx		#16
1$:		lsr		zp:_Zp+3		; next bit of b
		ror		zp:_Zp+2
		bcc		2$
		clc					; bit set: add a to the product
		lda		mul_lo
		adc		zp:_Zp
		sta		mul_lo
		lda		mul_hi
		adc		zp:_Zp+1
		sta		mul_hi
2$:		asl		zp:_Zp			; a * 2
		rol		zp:_Zp+1
		dex
		bne		1$
		lda		mul_lo
		sta		zp:_Zp
		lda		mul_hi
		sta		zp:_Zp+1
		rts

		.section	zdata,bss
mul_lo:		.space		1
mul_hi:		.space		1
