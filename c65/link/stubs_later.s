;;; Stubs of the units that are not written yet (c65/Makefile, make full): what the engine links against until they exist.
;;; Test and size reports only, not part of the game: every routine is an RTS (a returned value is undefined),
;;; except hw_mul16 (software).

		.rtmodel	cpu, "*"
		.extern		_Zp

		.section	zdata,bss
		.public		input_cursor_x, input_cursor_y, num_objects_drawn
input_cursor_x:	.space		2
input_cursor_y:	.space		2
num_objects_drawn: .space	1

		.section	code, noreorder

;;; display and gfx
		.public		gfx2_fade_in
gfx2_fade_in:
		.public		gfx2_fade_out
gfx2_fade_out:
		.public		gfx2_update_flashlight
gfx2_update_flashlight:
		.public		gfx_apply_actor_masking
gfx_apply_actor_masking:
		.public		gfx_change_interface_text_style
gfx_change_interface_text_style:
		.public		gfx_clear_dialog
gfx_clear_dialog:
		.public		gfx_clear_inventory
gfx_clear_inventory:
		.public		gfx_clear_sentence
gfx_clear_sentence:
		.public		gfx_clear_verbs
gfx_clear_verbs:
		.public		gfx_disable_flashlight
gfx_disable_flashlight:
		.public		gfx_draw_actor_cel
gfx_draw_actor_cel:
		.public		gfx_enable_flashlight
gfx_enable_flashlight:
		.public		gfx_finalize_actor_drawing
gfx_finalize_actor_drawing:
		.public		gfx_helpscreen
gfx_helpscreen:
		.public		gfx_prepare_actor_drawing
gfx_prepare_actor_drawing:
		.public		gfx_print_dialog
gfx_print_dialog:
		.public		gfx_print_interface_text
gfx_print_interface_text:
		.public		gfx_reset_actor_drawing
gfx_reset_actor_drawing:
		.public		gfx_reset_actor_palette
gfx_reset_actor_palette:
		.public		gfx_reset_palettes
gfx_reset_palettes:
		.public		gfx_start
gfx_start:
		.public		gfx_update_cursor
gfx_update_cursor:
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
		.public		c64_sound_is_playing
c64_sound_is_playing:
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

;;; input
		.public		input_button_pressed
input_button_pressed:
		.public		input_init
input_init:
		.public		input_key_pressed
input_key_pressed:
		.public		input_update
input_update:
		rts

;;; diskio on the F011
		.public		diskio_check_motor_off
diskio_check_motor_off:
		.public		diskio_close_for_reading
diskio_close_for_reading:
		.public		diskio_close_for_writing
diskio_close_for_writing:
		.public		diskio_continue_resource_loading
diskio_continue_resource_loading:
		.public		diskio_file_exists
diskio_file_exists:
		.public		diskio_init
diskio_init:
		.public		diskio_insert_savegames_image
diskio_insert_savegames_image:
		.public		diskio_load_file
diskio_load_file:
		.public		diskio_load_game_objects
diskio_load_game_objects:
		.public		diskio_load_index
diskio_load_index:
		.public		diskio_open_for_reading
diskio_open_for_reading:
		.public		diskio_open_for_writing
diskio_open_for_writing:
		.public		diskio_read
diskio_read:
		.public		diskio_start_resource_loading
diskio_start_resource_loading:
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
