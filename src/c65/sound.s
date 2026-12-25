;;; SID sound of the C65: replaces sound_sid.c, same entry names and prototypes (sound_sid.h).
;;; A port of its C, names 1:1, so a change there is
;;; ported by hand. Channels 0-2 voices, 3 filter, 4-6 pulse width.
;;;
;;; The driver runs in the code window from its own bank (chip $16000). The sound file (60.LFL, decoded: u32 size, u16
;;; offset per sound, the sounds) stays in the REC block rec_sid_data and shows at $8000 while the driver runs: the
;;; address of a sound is $8000 + its offset, nothing is loaded or locked in the heap. sound_c65.c loads the file and
;;; tells the driver which script runs.
;;;
;;; The frame's update runs in the line 252 handler (irq.s). A call of the main loop sets `sound_busy`: the handler then
;;; leaves the driver alone and plays the missed frame the next time. So the two never meet in the driver's variables,
;;; and no call switches the interrupts off.
;;; SID writes go to a queue, which only the handler empties (sid_flush): SLOW runs in one place, never between the
;;; splits.

		.rtmodel cpu, "*"

		.extern	_Zp, map_regs
		.extern	raster_irq_counter, game_paused, irq_wait_vsync
		.extern	sound_script_context

SID1:		.equ	0xd400		; left
SID2:		.equ	0xd420		; right
VIC_SPEED:	.equ	0xd031		; bit 6 FAST; the other bits are 0 from line 188 to line 60
SLOW:		.equ	0x00
FAST:		.equ	0x40
SOUND_BANK_A:	.equ	0x40		; MAP: the sound bank (chip $16000) in the code window, as map_cs_sound (map.s)
SOUND_BANK_X:	.equ	0x21
SOUND_FILE:	.equ	0x8000		; where the sound file shows
NUM_SOUND_SLOTS: .equ	6
NUM_RES_SLOTS:	.equ	9
SID_QUEUE_SIZE:	.equ	255
MAX_MISSED_FRAMES: .equ	3		; more are dropped
FINALE_START:	.equ	99		; the first sound of script 66 (the finale), then
FINALE_SOUND:	.equ	100		; this one, below all that follows
SCRIPT_MUSIC:	.equ	95		; the music of the Amiga's scripts, for all pieces (map_sound_id)
SNORES:		.equ	81		; the sound of the title: the intro is paced by it and by its music (intro_timing.c)
CATCH_UP_LINE:	.equ	285		; no second frame in one handler from this line on: it has to end before line 60

		.section rec_sid_data
file_map:	.equ	.sectionStart rec_sid_data - SOUND_FILE ; MAP offset of the upper region
file_dma:	.equ	.sectionStart rec_sid_data - 0x80000 + 0x400000

		.section cdata_init
		.public	sound_file_dma_bank
sound_file_dma_bank: .byte .byte2 file_dma ; bits 16-23; the block starts on a bank boundary (sound_c65.c)

		.section zdata,bss
		.public	sound_busy
sound_busy:	.space	1		; not 0: a call runs, or c64_sound_init did not yet (irq_setup_handlers sets 1)
sound_call_id:	.space	1		; the arguments of a call, then its result
sound_call_flags: .space 1

;;; --- the entries: always mapped -------------------------------------------------------------------------

		.section code

;;; void c64_sound_init(void);   (sound_sid.c) After sound_load; interrupts off.  Uses: A, X, Y, Z, _Zp 0-23.
		.public	c64_sound_init
c64_sound_init:	ldx	#CALL_INIT
		jsr	sound_call
		lda	#0		; the handler may play
		sta	sound_busy
		rts

;;; void c64_start_sound(uint8_t sound_id, uint8_t flags);   Uses: as above (all entries).
		.public	c64_start_sound
c64_start_sound: ldx	#CALL_START
		bra	sound_call_2

;;; void c64_stop_sound(uint8_t sound_id, uint8_t flags);
		.public	c64_stop_sound
c64_stop_sound:	ldx	#CALL_STOP
		bra	sound_call_2

;;; uint8_t c64_sound_is_playing(uint8_t sound_id, uint8_t flags);
		.public	c64_sound_is_playing
c64_sound_is_playing: ldx #CALL_IS_PLAYING
					; falls through

;;; sound_call_2: as sound_call, with the second argument of the C prototype (_Zp[0]).
sound_call_2:	ldy	zp:_Zp
		sty	sound_call_flags
					; falls through

;;; sound_call: private. Maps the bank and the sound file, runs an entry of the bank, maps the caller's windows again.
;;; In: X = CALL_*, A = sound id.  Out: A = the result.  Clobbers: X, Y, Z, _Zp 0-23.
;;; Cycles: 140 without the entry.
sound_call:	inc	sound_busy	; first: the handler leaves the driver alone from here on
		sta	sound_call_id
		phw	map_regs	; the caller's map
		phw	map_regs+2
		phx
		lda	#SOUND_BANK_A	; the shadow, then the MAP
		sta	zp:map_regs
		ldx	#SOUND_BANK_X
		stx	zp:map_regs+1
		ldy	#.byte1 file_map
		sty	zp:map_regs+2
		lda	#.byte2 file_map
		ora	#0x30		; blocks 4 and 5
		taz
		stz	zp:map_regs+3
		lda	#SOUND_BANK_A
		map
		eom
		plx
		jsr	(sound_calls,x)
		sta	sound_call_id
		pla
		sta	zp:map_regs+3
		taz
		ply
		sty	zp:map_regs+2
		plx
		stx	zp:map_regs+1
		pla
		sta	zp:map_regs
		map
		eom
		dec	sound_busy
		lda	sound_call_id
		rts

		.public	c64_stop_music
c64_stop_music:	ldx	#CALL_STOP_MUSIC
		bra	sound_call

		.public	c64_stop_all_sounds
c64_stop_all_sounds: ldx #CALL_STOP_ALL
		bra	sound_call

;;; void c64_sound_handle_play_triggers(void);   Once a cycle of the main loop: starts the sounds c64_start_sound noted.
		.public	c64_sound_handle_play_triggers
c64_sound_handle_play_triggers: ldx #CALL_HANDLE_TRIGGERS
		bra	sound_call

;;; void c64_mute_sounds(uint8_t mute);
		.public	c64_mute_sounds
c64_mute_sounds: ldx	#CALL_MUTE
		bra	sound_call

;;; uint8_t c64_get_music_timer(void);
		.public	c64_get_music_timer
c64_get_music_timer: ldx #CALL_MUSIC_TIMER
		bra	sound_call

;;; uint16_t c64_get_intro_position(void);   (intro_timing.h) The frames played so far of the music or, without one, of the
;;; snores; 0xffff: neither plays.
		.public	c64_get_intro_position
c64_get_intro_position: ldx #CALL_INTRO_POSITION
		jsr	sound_call
		ldx	sound_call_flags
		sta	zp:_Zp
		stx	zp:_Zp+1
		rts

;;; void c64_sound_update(void);   Called by the line 252 handler (irq.s) only, every frame, the I/O visible: maps the
;;; bank and the file and leaves them so, the handler restores the MAP from map_regs.  Uses: A, X, Y, Z.
;;; Cycles: 7300 on average with music, up to 15600.
		.public	c64_sound_update
c64_sound_update:
		lda	sound_busy
		bne	1$
		lda	#.byte2 file_map
		ora	#0x30		; blocks 4 and 5
		taz
		lda	#SOUND_BANK_A
		ldx	#SOUND_BANK_X
		ldy	#.byte1 file_map
		map
		eom
		jmp	sound_update
1$:		rts

;;; --- the driver's variables -----------------------------------------------------------------------------

		.section zzpage,bss
mapped:		.space	2		; RES_MAPPED: the sound in use
song_ptr:	.space	2		; ptr1 of the song readers
chan_buffer_ptr: .space	2
chan_buffer_src_ptr: .space 2
song_y:		.space	1		; y of the song readers
temp:		.space	1
temp2:		.space	1
word_lo:	.space	1
word_hi:	.space	1

		.section bss_sound_sid,bss
sound_frame:	.space	1		; raster_irq_counter at the last update
frames_due:	.space	1
num_sounds:	.space	1		; entries of the index
sid_queue_count: .space	1
sid_queue_reg:	.space	SID_QUEUE_SIZE
sid_queue_value: .space	SID_QUEUE_SIZE
; --- state cleared by sound_init (zero block) ---
state_start:
sound_triggers:	.space	NUM_SOUND_SLOTS
res_id:		.space	NUM_RES_SLOTS
res_page:	.space	NUM_RES_SLOTS*2
res_count:	.space	NUM_RES_SLOTS
resID_song:	.space	1
res_page_music:	.space	2
act_res_page_music: .space 2
statusBits1A:	.space	1
statusBits1B:	.space	1
busyChannelBits: .space	1
SIDReg23:	.space	1
SIDReg23Stuff:	.space	1
SIDReg24:	.space	1
songFileOrChanBufData: .space 2
initializing:	.space	1
soundInQueue:	.space	1
isVoiceChannel:	.space	1
isMusicPlaying:	.space	1
swapVarLoaded:	.space	1
bgSoundActive:	.space	1
filterUsed:	.space	1
bgSoundResID:	.space	1
freeChannelCount: .space 1
usedChannelBits: .space	1
var481A:	.space	1
songChannelBits: .space	1
pulseWidthSwapped: .space 1
swapPrepared:	.space	1
filterSwapped:	.space	1
SIDReg24_HiNibble: .space 1
keepSwapVars:	.space	1
actFilterHasLowerPrio: .space 1
chansWithLowerPrioCount: .space 1
minChanPrio:	.space	1
minChanPrioIndex: .space 1
music_timer:	.space	1
intro_position:	.space	2		; frames since a music or the snores began (ours)
;;; arrays by channel (7)
soundQueue:	.space	7		; _soundQueue (-1 = empty; set by sound_init)
channelMap:	.space	7
chanloop:	.space	7
songPosUpdateCounter: .space 7		; songPosUpdateCounter
chanPrio:	.space	7
waveCtrlReg:	.space	7
freqReg_lo:	.space	7		; freqReg
freqReg_hi:	.space	7
vec6_lo:	.space	7		; vec6
vec6_hi:	.space	7
songFileOrChanBufOffset_lo: .space 7	; songFileOrChanBufOffset
songFileOrChanBufOffset_hi: .space 7
freqDelta_lo:	.space	7		; freqDelta
freqDelta_hi:	.space	7
freqDeltaCounter_lo: .space 7		; freqDeltaCounter
freqDeltaCounter_hi: .space 7
songPosPtr_lo:	.space	7		; songPosPtr
songPosPtr_hi:	.space	7
vec20_lo:	.space	7		; vec20
vec20_hi:	.space	7
;;; by voice (3)
attackReg:	.space	3
sustainReg:	.space	3
phaseBit:	.space	3		; phaseBit
releasePhase:	.space	3		; releasePhase
chanFileData_lo: .space	3		; chanFileData
chanFileData_hi: .space	3
chanDataOffset_lo: .space 3		; chanDataOffset
chanDataOffset_hi: .space 3
stepTbl:	.space	66		; stepTbl 33 words (lo at +0, hi at +33)
;;; swap area (reset_swap_vars clears it)
swap_area_start:
swapAttack:	.space	2
swapSustain:	.space	2
swapSongPrio:	.space	3
swapChannelMap:	.space	3
swapSongPosUpdateCounter: .space 3
swapWaveCtrlReg: .space	3
swapSongPosPtr_lo: .space 3
swapSongPosPtr_hi: .space 3
swapFreqReg_lo:	.space	3
swapFreqReg_hi:	.space	3
swapFreqDeltaCounter_lo: .space 3
swapFreqDeltaCounter_hi: .space 3
swapFreqDelta_lo: .space 3
swapFreqDelta_hi: .space 3
swapVec20_lo:	.space	3
swapVec20_hi:	.space	3
swapSongFileOrChanBufOffset_lo: .space 3
swapSongFileOrChanBufOffset_hi: .space 3
swap_area_end:
state_end:
chanBuffer:	.space	135		; chanBuffer[3][45], set by sound_init
;;; function variables
release_channel_channel: .space 1
func_4F45_channel: .space 1
set_sid_freq_as_channel: .space 1
update_freq_channel: .space 1
read_song_chunk_channel: .space 1
process_song_data_channel: .space 1
handle_music_buffer_channel: .space 1
music_keep:	.space	1
music_l1_value:	.space	1
music_freq_lo:	.space	1
music_freq_hi:	.space	1
music_step_lo:	.space	1
music_step_hi:	.space	1
read_song_chunk_cmd: .space 1
reserve_channel_prio: .space 1
reserve_channel_res_index: .space 1
init_sound_res_id: .space 1
init_sound_flags: .space 1
requested_channels: .space 1
sound_prio:	.space	1
filter_needed:	.space	1
filter_blocked:	.space	1
init_sound_x:	.space	1
init_sound_x0:	.space	1
vec6_offset:	.space	1
map_id:		.space	1
replace_id:	.space	1
wait_frames:	.space	1
wait_id:	.space	1
start_sound_nr:	.space	1
lock_resource_res_index: .space 1
release_resource_res_index: .space 1
release_resource_flags: .space 1
swap_vars_channel: .space 1
swap_vars_index: .space	1
stop_sound_nr:	.space	1
map_flags:	.space	1
sid_write_save_y: .space 1
set_sid_freq_as_reg: .space 1
get_resource_temp: .space 1
setup_song_ptr_channel: .space 1
setup_song_ptr_res_index: .space 1
release_res_channels_res_index: .space 1
set_sid_wave_ctrl_reg_value: .space 1
trigger_index:	.space	1
;;; what map_sound_id asks of the VM (sound_script_context, sound_c65.c)
		.public	sound_context_room, sound_context_global, sound_context_script_id
		.public	sound_context_object_id
sound_context_room: .space 1		; VAR_REAL_SELECTED_ROOM
sound_context_global: .space 1		; not 0: a global script runs, its number in script_id
sound_context_script_id: .space 1
sound_context_object_id: .space 2	; else the object whose script runs

;;; --- the bank -------------------------------------------------------------------------------------------

		.section cdata_sound_sid	; not in the code: check4510.py decodes that

;;; The entries sound_call jumps to; CALL_* are the offsets.
sound_calls:	.word	sound_init, sound_start, sound_stop, sound_is_playing, sound_stop_music, stop_all_sounds
		.word	sound_handle_triggers, sound_mute, sound_music_timer, sound_intro_position
CALL_INIT:	.equ	0
CALL_START:	.equ	2
CALL_STOP:	.equ	4
CALL_IS_PLAYING: .equ	6
CALL_STOP_MUSIC: .equ	8
CALL_STOP_ALL:	.equ	10
CALL_HANDLE_TRIGGERS: .equ 12
CALL_MUTE:	.equ	14
CALL_MUSIC_TIMER: .equ	16
CALL_INTRO_POSITION: .equ 18

BITMASK:	.byte	0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40
BITMASK_INV:	.byte	0xfe, 0xfd, 0xfb, 0xf7, 0xef, 0xdf, 0xbf
SID_REG_OFFSET:	.byte	0, 7, 14, 21, 2, 9, 16
chanBuffer_lo:	.byte	.byte0 chanBuffer, .byte0 (chanBuffer+45), .byte0 (chanBuffer+90)
chanBuffer_hi:	.byte	.byte1 chanBuffer, .byte1 (chanBuffer+45), .byte1 (chanBuffer+90)
chanBuffer_init:			; chanBuffer initial contents (voice 0 differs in byte 19)
		.byte	0x00,0x00,0x00,0x00,0x7f,0x01,0x19,0x00, 0x00,0x00,0x2d,0x00,0x00,0x00,0x00,0x00
		.byte	0x00,0x00,0xf0,0x40,0x10,0x04,0x00,0x00, 0x00,0x04,0x27,0x03,0xff,0xff,0x01,0x00
		.byte	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00
		.byte	0x00,0x00,0x00,0x00,0x7f,0x01,0x19,0x00, 0x00,0x00,0x2d,0x00,0x00,0x00,0x00,0x00
		.byte	0x00,0x00,0xf0,0x20,0x10,0x04,0x00,0x00, 0x00,0x04,0x27,0x03,0xff,0xff,0x02,0x00
		.byte	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00
		.byte	0x00,0x00,0x00,0x00,0x7f,0x01,0x19,0x00, 0x00,0x00,0x2d,0x00,0x00,0x00,0x00,0x00
		.byte	0x00,0x00,0xf0,0x20,0x10,0x04,0x00,0x00, 0x00,0x04,0x27,0x03,0xff,0xff,0x02,0x00
		.byte	0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00
freq_table_lo:
		.byte	0x00, 0x07, 0x18, 0x28, 0x39, 0x59, 0x6a, 0x7a, 0x8b, 0xac, 0xbc, 0xdd
		.byte	0xfe, 0x1f, 0x40, 0x61, 0x81, 0xa2, 0xd4, 0xf5, 0x26, 0x57, 0x89, 0xba
		.byte	0xfc, 0x2d, 0x6f, 0xb1, 0x03, 0x45, 0x97, 0xe9, 0x4c, 0xaf, 0x11, 0x74
		.byte	0xe7, 0x6b, 0xee, 0x72, 0x06, 0x9a, 0x3e, 0xe3, 0x98, 0x5d, 0x23, 0xf8
		.byte	0xdf, 0xd5, 0xcc, 0xe4, 0xfb, 0x34, 0x6c, 0xc6, 0x30, 0xaa, 0x45, 0xf1
		.byte	0xbd, 0x9a, 0x98, 0xb7, 0xf7, 0x57, 0xd9, 0x8c, 0x5f, 0x64, 0x8a, 0xe2
		.byte	0x7b, 0x35, 0x41, 0x7f, 0xee, 0xaf, 0xc2, 0x17, 0xbf, 0xb9, 0x15, 0xd4
		.byte	0xf6, 0x7a, 0x72, 0xed, 0xec, 0x6e, 0x84, 0x2f, 0x7e, 0x71, 0x2a, 0x98
		.byte	0xdb
freq_table_hi:
		.byte	0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01
		.byte	0x01, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x03, 0x03, 0x03, 0x03
		.byte	0x03, 0x04, 0x04, 0x04, 0x05, 0x05, 0x05, 0x05, 0x06, 0x06, 0x07, 0x07
		.byte	0x07, 0x08, 0x08, 0x09, 0x0a, 0x0a, 0x0b, 0x0b, 0x0c, 0x0d, 0x0e, 0x0e
		.byte	0x0f, 0x10, 0x11, 0x12, 0x13, 0x15, 0x16, 0x17, 0x19, 0x1a, 0x1c, 0x1d
		.byte	0x1f, 0x21, 0x23, 0x25, 0x27, 0x2a, 0x2c, 0x2f, 0x32, 0x35, 0x38, 0x3b
		.byte	0x3f, 0x43, 0x47, 0x4b, 0x4f, 0x54, 0x59, 0x5f, 0x64, 0x6a, 0x71, 0x77
		.byte	0x7e, 0x86, 0x8e, 0x96, 0x9f, 0xa9, 0xb3, 0xbe, 0xc9, 0xd5, 0xe2, 0xef
		.byte	0xfd

		.section code_sound_sid

; --- SID queue ---------------------------------------------------------------------------------------------------
;;; sid_write: X = register, A = value. Keeps X, Y.
sid_write:
		sty	sid_write_save_y
		ldy	sid_queue_count
		cpy	#SID_QUEUE_SIZE
		bcs	1$		; full: dropped
		sta	sid_queue_value,y
		pha
		txa
		sta	sid_queue_reg,y
		pla
		inc	sid_queue_count
1$:		ldy	sid_write_save_y
		rts

;;; sid_flush: the queued writes to both SIDs, in order, in SLOW (an access in FAST can be lost). Only from the line 252
;;; handler: VIC_SPEED is written whole.  Clobbers: A, X, Y.  Cycles: 25 SLOW ones a write (half a line).
		.public	sid_flush, sid_queue_count, sid_queue_reg, sid_queue_value
sid_flush:	ldy	sid_queue_count
		beq	2$
		lda	#SLOW
		sta	VIC_SPEED
		ldy	#0
1$:		ldx	sid_queue_reg,y
		lda	sid_queue_value,y
		sta	SID1,x
		sta	SID2,x
		iny
		cpy	sid_queue_count
		bne	1$
		lda	#FAST
		sta	VIC_SPEED
		lda	#0
		sta	sid_queue_count
2$:		rts

; --- small helpers ----------------------------------------------------------------------------------------------
;;; song_get_byte: A = song byte at song_y.
song_get_byte:
		ldy	zp:song_y
		lda	(zp:song_ptr),y
		rts

;;; song_get_word: word_lo/word_hi = song word at song_y-1.
song_get_word:
		ldy	zp:song_y
		dey
		lda	(zp:song_ptr),y
		sta	zp:word_lo
		iny
		lda	(zp:song_ptr),y
		sta	zp:word_hi
		rts

;;; song_set_ptr: song_ptr = songPosPtr[X].
song_set_ptr:
		lda	songPosPtr_lo,x
		sta	zp:song_ptr
		lda	songPosPtr_hi,x
		sta	zp:song_ptr+1
		rts

; --- start-up ---------------------------------------------------------------------------------------------------
;;; sound_init (c64_sound_init): clears the state, queue -1, chanBuffer, SID reset.
sound_init:
		lda	SOUND_FILE + 6	; the offset of sound 1, the first in the file: 4 + 2 * number of sounds
		sec
		sbc	#4
		lsr	a
		sta	num_sounds
		lda	raster_irq_counter
		sta	sound_frame
		lda	#0
		sta	sid_queue_count
		ldx	#0
1$:		sta	state_start,x	; the state block: 256 bytes, then the rest
		inx
		bne	1$
2$:		sta	state_start+256,x
		inx
		cpx	#.byte0 (state_end - state_start)
		bne	2$
		ldx	#6
		lda	#0xff
3$:		sta	soundQueue,x
		dex
		bpl	3$
		ldx	#0
4$:		lda	chanBuffer_init,x
		sta	chanBuffer,x
		inx
		cpx	#135
		bne	4$
		ldx	#4		; synchronise the waveform generators
		lda	#8
		jsr	sid_write
		ldx	#11
		jsr	sid_write
		ldx	#18
		jsr	sid_write
		lda	#0
		ldx	#4
		jsr	sid_write
		ldx	#11
		jsr	sid_write
		ldx	#18
		jsr	sid_write
;;; reset_sid
		lda	#0x0f
		sta	SIDReg24
		lda	#0
		ldx	#4
		jsr	sid_write
		ldx	#11
		jsr	sid_write
		ldx	#18
		jsr	sid_write
		ldx	#23
		jsr	sid_write
		ldx	#21
		jsr	sid_write
		ldx	#22
		jsr	sid_write
		ldx	#24
		lda	SIDReg24
		jsr	sid_write
		jsr	reset_player_state
		rts

reset_player_state:
		lda	#1
		sta	initializing
		ldx	#5
		lda	#0
1$:		sta	sound_triggers,x
		dex
		bpl	1$
		sta	isMusicPlaying
		ldx	#6
2$:		phx
		jsr	release_channel
		plx
		dex
		bpl	2$
		lda	#0
		sta	statusBits1B
		sta	statusBits1A
		sta	swapPrepared
		sta	filterSwapped
		sta	pulseWidthSwapped
		lda	#3
		sta	freeChannelCount
		ldx	#NUM_RES_SLOTS-1
		lda	#0
3$:		sta	res_count,x
		dex
		bpl	3$
		sta	initializing
		rts

; --- channels ---------------------------------------------------------------------------------------------------
;;; stop_channel: X = channel.
stop_channel:
		lda	#0
		sta	songPosUpdateCounter,x
		lda	busyChannelBits
		and	BITMASK_INV,x
		sta	busyChannelBits
		cpx	#4
		bcc	1$
		lda	#0
		sta	channelMap,x
1$:		rts

;;; set_sid_wave_ctrl_reg: X = channel.
set_sid_wave_ctrl_reg:
		cpx	#3
		bcs	1$
		phx
		lda	SID_REG_OFFSET,x
		clc
		adc	#4
		sta	set_sid_wave_ctrl_reg_value
		lda	waveCtrlReg,x
		ldx	set_sid_wave_ctrl_reg_value
		jsr	sid_write
		plx
1$:		rts

;;; clear_sid_waveform: X = channel.
clear_sid_waveform:
		lda	isMusicPlaying
		bne	1$
		lda	var481A
		cmp	#0xff
		bne	1$
		lda	waveCtrlReg,x
		and	#0x0e
		sta	waveCtrlReg,x
		jmp	set_sid_wave_ctrl_reg
1$:		rts

count_free_channels:
		lda	#0
		sta	freeChannelCount
		ldx	#2
1$:		lda	usedChannelBits
		and	BITMASK,x
		bne	2$
		inc	freeChannelCount
2$:		dex
		bpl	1$
		rts

;;; unlock_resource: A = id.
unlock_resource:
		sta	lock_resource_res_index
		cmp	#6
		bcs	1$
		cmp	#2
		bne	4$
1$:		ldx	#NUM_RES_SLOTS-1
2$:		lda	res_id,x
		cmp	lock_resource_res_index
		bne	3$
		lda	res_count,x
		beq	3$
		dec	res_count,x
3$:		dex
		bpl	2$
4$:		rts

;;; safe_unlock_resource: A = id.
safe_unlock_resource:
		ldx	isMusicPlaying
		bne	1$
		jmp	unlock_resource
1$:		rts

;;; lock_resource: A = id.
lock_resource:
		ldx	isMusicPlaying
		bne	4$
		sta	lock_resource_res_index
		cmp	#6
		bcs	1$
		cmp	#2
		bne	4$
1$:		ldx	#0
2$:		lda	res_id,x
		cmp	lock_resource_res_index
		beq	3$
		inx
		cpx	#NUM_RES_SLOTS
		bne	2$
		rts
3$:		inc	res_count,x
4$:		rts

;;; reserve_channel: X = channel, A = priority, Y = resource id.
reserve_channel:
		sta	reserve_channel_prio
		sty	reserve_channel_res_index
		cpx	#3
		bne	1$
		lda	#1
		sta	filterUsed
		bra	2$
1$:		bcs	2$
		lda	usedChannelBits
		ora	BITMASK,x
		sta	usedChannelBits
		phx
		jsr	count_free_channels
		plx
2$:		lda	reserve_channel_prio
		sta	chanPrio,x
		lda	reserve_channel_res_index
		jmp	lock_resource

;;; reserve_sound_voice: A = priority, Y = resource id. Out X = voice (0 if none).
reserve_sound_voice:
		sta	zp:temp
		ldx	#2
1$:		lda	usedChannelBits
		and	BITMASK,x
		bne	2$
		phx
		lda	zp:temp
		jsr	reserve_channel
		plx
		rts
2$:		dex
		bpl	1$
		ldx	#0
		rts

; --- swap variables ---------------------------------------------------------------------------------------------
sw8:		.macro	ca, cb
		lda	\ca,x
		pha
		lda	\cb,y
		sta	\ca,x
		pla
		sta	\cb,y
		.endm

;;; swap_vars: X = channel, Y = swap index.
swap_vars:
		cpx	#3
		bcs	1$
		sw8	attackReg, swapAttack
		sw8	sustainReg, swapSustain
1$:		sw8	chanPrio, swapSongPrio
		sw8	channelMap, swapChannelMap
		sw8	songPosUpdateCounter, swapSongPosUpdateCounter
		sw8	waveCtrlReg, swapWaveCtrlReg
		sw8	songPosPtr_lo, swapSongPosPtr_lo
		sw8	songPosPtr_hi, swapSongPosPtr_hi
		sw8	freqReg_lo, swapFreqReg_lo
		sw8	freqReg_hi, swapFreqReg_hi
		sw8	freqDeltaCounter_lo, swapFreqDeltaCounter_lo
		sw8	freqDeltaCounter_hi, swapFreqDeltaCounter_hi
		sw8	freqDelta_lo, swapFreqDelta_lo
		sw8	freqDelta_hi, swapFreqDelta_hi
		sw8	vec20_lo, swapVec20_lo
		sw8	vec20_hi, swapVec20_hi
		sw8	songFileOrChanBufOffset_lo, swapSongFileOrChanBufOffset_lo
		sw8	songFileOrChanBufOffset_hi, swapSongFileOrChanBufOffset_hi
		rts

reset_swap_vars:
		lda	#0
		ldx	#swap_area_end - swap_area_start - 1
1$:		sta	swap_area_start,x
		dex
		bpl	1$
		rts

;;; prepare_swap_vars: X = channel.
prepare_swap_vars:
		cpx	#4
		bcs	5$
		cpx	#3
		bcs	3$
		stx	zp:temp
		lda	keepSwapVars
		bne	1$
		jsr	reset_swap_vars
1$:		ldx	zp:temp
		ldy	#0
		jsr	swap_vars
		ldx	zp:temp
		lda	busyChannelBits
		and	BITMASK+4,x
		beq	2$
		txa
		clc
		adc	#4
		tax
		ldy	#1
		jsr	swap_vars
		lda	#1
		sta	pulseWidthSwapped
2$:		bra	4$
3$:		bne	5$		; X = 3 only
		lda	SIDReg24
		and	#0x70
		sta	SIDReg24_HiNibble
		jsr	reset_swap_vars
		lda	#1
		sta	keepSwapVars
		ldx	#3
		ldy	#2
		jsr	swap_vars
		lda	#1
		sta	filterSwapped
4$:		lda	#1
		sta	swapPrepared
5$:		rts

;;; set_sid_freq_as: X = channel.
set_sid_freq_as:
		lda	swapVarLoaded
		bne	1$
		stx	set_sid_freq_as_channel
		lda	SID_REG_OFFSET,x
		sta	set_sid_freq_as_reg
		tax
		ldy	set_sid_freq_as_channel
		lda	freqReg_lo,y
		jsr	sid_write
		ldx	set_sid_freq_as_reg
		inx
		ldy	set_sid_freq_as_channel
		lda	freqReg_hi,y
		jsr	sid_write
		ldy	set_sid_freq_as_channel
		cpy	#3
		bcs	1$
		lda	set_sid_freq_as_reg
		clc
		adc	#5
		tax
		lda	attackReg,y
		jsr	sid_write
		ldy	set_sid_freq_as_channel
		ldx	set_sid_freq_as_reg
		inx
		inx
		inx
		inx
		inx
		inx
		lda	sustainReg,y
		jsr	sid_write
1$:		ldx	set_sid_freq_as_channel
		rts

;;; use_swap_vars: X = channel.
use_swap_vars:
		cpx	#3
		lbcs	4$
		stx	zp:temp
		ldy	#0
		jsr	swap_vars
		ldx	zp:temp
		jsr	set_sid_freq_as
		lda	pulseWidthSwapped
		beq	1$
		lda	zp:temp
		clc
		adc	#4
		tax
		ldy	#1
		jsr	swap_vars
		lda	zp:temp
		clc
		adc	#4
		tax
		jsr	set_sid_freq_as
1$:		lda	filterSwapped
		beq	2$
		ldx	#3
		ldy	#2
		jsr	swap_vars
		ldx	zp:temp
		lda	SIDReg23Stuff
		and	#0xf0
		ora	BITMASK,x
		sta	SIDReg23
		ldx	#23
		jsr	sid_write
		lda	SIDReg24
		and	#0x0f
		ora	SIDReg24_HiNibble
		sta	SIDReg24
		ldx	#24
		jsr	sid_write
		ldx	#21
		lda	freqReg_lo+3
		jsr	sid_write
		ldx	#22
		lda	freqReg_hi+3
		jsr	sid_write
		bra	3$
2$:		ldx	zp:temp
		lda	SIDReg23Stuff
		and	BITMASK_INV,x
		sta	SIDReg23
		ldx	#23
		jsr	sid_write
3$:		lda	#0
		sta	swapPrepared
		sta	pulseWidthSwapped
		sta	keepSwapVars
		sta	SIDReg24_HiNibble
		sta	filterSwapped
4$:		rts

;;; func_4F45: X = channel.
func_4F45:
		stx	func_4F45_channel
		lda	swapVarLoaded
		beq	2$
		cpx	#0
		bne	1$
		lda	#0
		sta	swapPrepared
		jsr	reset_swap_vars
1$:		lda	#0
		sta	pulseWidthSwapped
		bra	8$
2$:		cpx	#3
		bne	3$
		lda	#0
		sta	filterUsed
3$:		lda	chanPrio,x
		cmp	#1
		bne	5$
		lda	var481A
		cmp	#1
		bne	4$
		ldx	func_4F45_channel
		jsr	prepare_swap_vars
		bra	7$
4$:		ldx	func_4F45_channel
		cpx	#3
		bcs	7$
		jsr	clear_sid_waveform
		bra	7$
5$:		cpx	#3
		bcs	7$
		lda	bgSoundActive
		beq	7$
		lda	swapPrepared
		beq	7$
		lda	filterSwapped
		beq	6$
		lda	filterUsed
		bne	7$
6$:		lda	busyChannelBits
		ora	BITMASK,x
		sta	busyChannelBits
		jsr	use_swap_vars
		ldx	func_4F45_channel
		lda	waveCtrlReg,x
		ora	#1
		sta	waveCtrlReg,x
		jsr	set_sid_wave_ctrl_reg
		ldx	func_4F45_channel
		lda	channelMap,x
		jmp	safe_unlock_resource
7$:		ldx	func_4F45_channel
		lda	#0
		sta	chanPrio,x
		lda	usedChannelBits
		and	BITMASK_INV,x
		sta	usedChannelBits
		jsr	count_free_channels
8$:		ldx	func_4F45_channel
		lda	channelMap,x
		pha
		lda	#0
		sta	channelMap,x
		pla
		jmp	safe_unlock_resource

;;; release_channel: X = channel.
release_channel:
		stx	release_channel_channel
		jsr	stop_channel
		ldx	release_channel_channel
		cpx	#4
		bcs	3$
		cpx	#3
		bcs	1$
		lda	SIDReg23
		sta	SIDReg23Stuff
		jsr	clear_sid_waveform
1$:		ldx	release_channel_channel
		jsr	func_4F45
		ldx	release_channel_channel
		cpx	#3
		bcs	3$
		lda	SIDReg23
		cmp	SIDReg23Stuff
		beq	2$
		and	#7
		bne	2$
		lda	filterUsed
		beq	2$
		ldx	#3
		jsr	func_4F45
		ldx	#3
		jsr	stop_channel
2$:		lda	release_channel_channel
		clc
		adc	#4
		tax
		jmp	stop_channel
3$:		rts

;;; release_res_channels: A = id.
release_res_channels:
		sta	release_res_channels_res_index
		ldx	#3
1$:		lda	release_res_channels_res_index
		cmp	channelMap,x
		bne	2$
		phx
		jsr	release_channel
		plx
2$:		dex
		bpl	1$
		rts

;;; release_resource: A = id, Y = flags.
release_resource:
		sta	release_resource_res_index
		sty	release_resource_flags
		jsr	release_res_channels
		lda	release_resource_res_index
		cmp	bgSoundResID
		bne	2$
		lda	var481A
		cmp	#0xff
		bne	2$
		lda	release_resource_flags
		beq	1$
		lda	release_resource_res_index
		jsr	safe_unlock_resource
1$:		lda	#0
		sta	bgSoundResID
		sta	bgSoundActive
		sta	swapPrepared
		sta	pulseWidthSwapped
		jmp	reset_swap_vars
2$:		rts

;;; release_resource_unk: A = id.
release_resource_unk:
		ldx	#0xff
		stx	var481A
		ldy	#1
		jmp	release_resource

;;; stop_sound_intern: A = id, Y = flags.
stop_sound_intern:
		sta	zp:temp
		sty	zp:temp2
		ldx	#6
1$:		lda	soundQueue,x
		cmp	zp:temp
		bne	2$
		lda	#0xff
		sta	soundQueue,x
2$:		dex
		bpl	1$
		lda	#0xff
		sta	var481A
		lda	zp:temp
		ldy	zp:temp2
		jmp	release_resource

; --- song resources ---------------------------------------------------------------------------------------------
;;; get_resource: A = id. Out: word_lo/word_hi = address (0 = none), Z = 1 if none. Maps nothing (one window).
get_resource:
		ldx	#0
		stx	zp:word_hi
		stx	zp:word_lo
		cmp	#0
		beq	4$
		cmp	#6
		bcs	1$
		cmp	#3
		bcc	1$
		tax
		lda	chanBuffer_lo-3,x
		sta	zp:word_lo
		lda	chanBuffer_hi-3,x
		sta	zp:word_hi
		rts
1$:		sta	get_resource_temp
		ldx	#NUM_RES_SLOTS-1
2$:		lda	res_id,x
		cmp	get_resource_temp
		beq	3$
		dex
		bpl	2$
		lda	#0
		rts
3$:		txa
		asl	a
		tax
		lda	res_page,x
		sta	zp:mapped
		sta	zp:word_lo
		lda	res_page+1,x
		sta	zp:mapped+1
		sta	zp:word_hi
4$:		lda	zp:word_hi
		rts

;;; setup_song_ptr: X = channel. Out A = 1 (no resource), 0 (same), $ff (new pointer).
setup_song_ptr:
		stx	setup_song_ptr_channel
		lda	channelMap,x
		sta	setup_song_ptr_res_index
		jsr	get_resource
		ora	zp:word_lo
		bne	2$
		lda	setup_song_ptr_res_index
		jsr	release_resource_unk
		lda	setup_song_ptr_res_index
		cmp	bgSoundResID
		bne	1$
		lda	#0
		sta	bgSoundResID
		sta	bgSoundActive
		sta	swapPrepared
		sta	pulseWidthSwapped
1$:		lda	#1
		rts
2$:		ldx	setup_song_ptr_channel
		lda	zp:word_lo
		sta	songFileOrChanBufData
		lda	zp:word_hi
		sta	songFileOrChanBufData+1
		lda	songFileOrChanBufData
		cmp	vec20_lo,x
		bne	3$
		lda	songFileOrChanBufData+1
		cmp	vec20_hi,x
		beq	4$
3$:		lda	songFileOrChanBufData
		sta	vec20_lo,x
		clc
		adc	songFileOrChanBufOffset_lo,x
		sta	songPosPtr_lo,x
		lda	songFileOrChanBufData+1
		sta	vec20_hi,x
		adc	songFileOrChanBufOffset_hi,x
		sta	songPosPtr_hi,x
		lda	#0xff
		rts
4$:		lda	#0
		rts

;;; save_song_pos: X = channel, song_y = y: songPosPtr and offset += y + 1.
save_song_pos:
		lda	zp:song_y
		sec			; + 1
		adc	songPosPtr_lo,x
		sta	songPosPtr_lo,x
		lda	songPosPtr_hi,x
		adc	#0
		sta	songPosPtr_hi,x
		lda	zp:song_y
		sec
		adc	songFileOrChanBufOffset_lo,x
		sta	songFileOrChanBufOffset_lo,x
		lda	songFileOrChanBufOffset_hi,x
		adc	#0
		sta	songFileOrChanBufOffset_hi,x
		rts

reset_freq_delta:
		lda	#0
		sta	freqDeltaCounter_lo,x
		sta	freqDeltaCounter_hi,x
		sta	freqDelta_lo,x
		sta	freqDelta_hi,x
		rts

;;; read_set_sid_filter_and_props: song_ptr, song_y: SIDReg23 |= song_ptr[song_y]; SIDReg24 = song_ptr[song_y+1];
;;; song_y += 1.
read_set_sid_filter_and_props:
		ldy	zp:song_y
		lda	SIDReg23
		ora	(zp:song_ptr),y
		sta	SIDReg23
		ldx	#23
		jsr	sid_write
		inc	zp:song_y
		ldy	zp:song_y
		lda	(zp:song_ptr),y
		sta	SIDReg24
		ldx	#24
		jmp	sid_write

;;; update_freq: X = channel.
update_freq:
		stx	update_freq_channel
		lda	#0
		cpx	#3
		bcs	1$
		lda	#1
1$:		sta	isVoiceChannel
		lda	freqDeltaCounter_lo,x ; --freqDeltaCounter: without a sign, 0xfefe is a long time (int16_t in
		bne	2$		; sound_sid.c ends it at once, the C64 does not)
		lda	freqDeltaCounter_hi,x
		beq	3$		; was 0: over
		dec	freqDeltaCounter_hi,x
2$:		dec	freqDeltaCounter_lo,x
		lda	freqReg_lo,x
		clc
		adc	freqDelta_lo,x
		sta	freqReg_lo,x
		lda	freqReg_hi,x
		adc	freqDelta_hi,x
		sta	freqReg_hi,x
		jmp	set_sid_freq_as
3$:		jsr	read_song_chunk	; loads the counter again
		ldx	update_freq_channel
		jmp	set_sid_freq_as

;;; read_song_chunk: X = channel.
read_song_chunk:
		stx	read_song_chunk_channel
1$:		ldx	read_song_chunk_channel
		jsr	setup_song_ptr
		cmp	#1
		bne	2$
		lda	#1
		jmp	release_resource_unk
2$:		ldx	read_song_chunk_channel
		jsr	song_set_ptr
		ldy	#0
		lda	(zp:song_ptr),y
		sta	read_song_chunk_cmd
		bne	3$
		sta	songPosUpdateCounter,x
		lda	#0xff
		sta	var481A
		jmp	release_channel
3$:		lda	isVoiceChannel
		beq	6$
		lda	read_song_chunk_cmd
		and	#1
		beq	4$
		lda	waveCtrlReg,x
		ora	#1
		bra	5$
4$:		lda	waveCtrlReg,x
		and	#0xfe
5$:		sta	waveCtrlReg,x
6$:		lda	read_song_chunk_cmd
		and	#2
		beq	7$
		lda	#0xff
		sta	var481A
		jmp	release_channel
7$:		lda	#0
		sta	zp:song_y
		lda	read_song_chunk_cmd
		and	#4
		beq	8$
		inc	zp:song_y
		inc	zp:song_y
		jsr	song_get_word
		ldx	read_song_chunk_channel
		lda	zp:word_lo
		sta	freqReg_lo,x
		lda	zp:word_hi
		sta	freqReg_hi,x
		lda	read_song_chunk_cmd
		and	#0x40
		bne	9$
		inc	zp:song_y
		inc	zp:song_y
		jsr	song_get_word
		ldx	read_song_chunk_channel
		lda	zp:word_lo
		sta	freqDeltaCounter_lo,x
		lda	zp:word_hi
		sta	freqDeltaCounter_hi,x
		inc	zp:song_y
		inc	zp:song_y
		jsr	song_get_word
		ldx	read_song_chunk_channel
		lda	zp:word_lo
		sta	freqDelta_lo,x
		lda	zp:word_hi
		sta	freqDelta_hi,x
		bra	10$
8$:
9$:		jsr	reset_freq_delta
10$:		lda	isVoiceChannel
		beq	11$
		lda	read_song_chunk_cmd
		and	#8
		beq	11$
		ldx	read_song_chunk_channel
		lda	waveCtrlReg,x
		and	#0xfe
		sta	waveCtrlReg,x
		jsr	set_sid_wave_ctrl_reg
		inc	zp:song_y
		jsr	song_get_byte
		ldx	read_song_chunk_channel
		sta	attackReg,x
		inc	zp:song_y
		jsr	song_get_byte
		ldx	read_song_chunk_channel
		sta	sustainReg,x
		lda	read_song_chunk_cmd
		and	#1
		ora	waveCtrlReg,x
		sta	waveCtrlReg,x
11$:		lda	read_song_chunk_cmd
		and	#0x10
		lbeq	14$
		inc	zp:song_y
		jsr	song_get_byte
		sta	zp:temp		; curByte
		lda	isVoiceChannel
		beq	12$
		lda	zp:temp
		and	#1
		beq	12$
		lda	read_song_chunk_channel
		clc
		adc	#4
		tax
		lda	SID_REG_OFFSET,x
		pha
		inc	zp:song_y
		inc	zp:song_y
		ldy	zp:song_y
		dey
		lda	(zp:song_ptr),y
		plx
		phx
		jsr	sid_write
		ldy	zp:song_y
		lda	(zp:song_ptr),y
		plx
		inx
		jsr	sid_write
12$:		lda	zp:temp
		and	#2
		beq	13$
		inc	zp:song_y
		jsr	read_set_sid_filter_and_props
		inc	zp:song_y
		inc	zp:song_y
		ldy	zp:song_y
		dey
		lda	(zp:song_ptr),y
		ldx	#21
		jsr	sid_write
		ldy	zp:song_y
		lda	(zp:song_ptr),y
		ldx	#22
		jsr	sid_write
13$:		lda	zp:temp
		and	#4
		beq	14$
		ldx	read_song_chunk_channel
		jsr	reset_freq_delta
		inc	zp:song_y
		inc	zp:song_y
		jsr	song_get_word
		ldx	read_song_chunk_channel
		lda	zp:word_lo
		sta	freqDeltaCounter_lo,x
		lda	zp:word_hi
		sta	freqDeltaCounter_hi,x
14$:		lda	read_song_chunk_cmd
		and	#0x20
		beq	15$
		inc	zp:song_y
		jsr	song_get_byte
		ldx	read_song_chunk_channel
		sta	zp:temp
		lda	waveCtrlReg,x
		and	#0x0f
		ora	zp:temp
		sta	waveCtrlReg,x
15$:		lda	read_song_chunk_cmd
		bpl	18$		; bit 7: song position
		ldx	read_song_chunk_channel
		lda	#1
		sta	chanloop,x
		lda	songPosUpdateCounter,x
		cmp	#1
		bne	16$
		inc	zp:song_y
		inc	zp:song_y
		dec	songPosUpdateCounter,x
		jsr	save_song_pos
		jmp	1$
16$:		inc	zp:song_y
		jsr	song_get_byte
		sta	zp:temp
		ldx	read_song_chunk_channel
		lda	songPosPtr_lo,x
		sec
		sbc	zp:temp
		sta	songPosPtr_lo,x
		lda	songPosPtr_hi,x
		sbc	#0
		sta	songPosPtr_hi,x
		lda	songFileOrChanBufOffset_lo,x
		sec
		sbc	zp:temp
		sta	songFileOrChanBufOffset_lo,x
		lda	songFileOrChanBufOffset_hi,x
		sbc	#0
		sta	songFileOrChanBufOffset_hi,x
		inc	zp:song_y
		lda	songPosUpdateCounter,x
		bne	17$
		jsr	song_get_byte
		ldx	read_song_chunk_channel
		sta	songPosUpdateCounter,x
		jmp	1$
17$:		dec	songPosUpdateCounter,x
		jmp	1$
18$:		ldx	read_song_chunk_channel
		jmp	save_song_pos

;;; process_song_data: X = channel.
process_song_data:
		stx	process_song_data_channel
		lda	soundQueue,x
		sta	channelMap,x
		lda	#0xff
		sta	soundQueue,x
		lda	#0
		sta	songPosUpdateCounter,x
		cpx	#3
		bcc	1$
		lda	#0
		.byte	0x2c		; bit abs: skip the next lda
1$:		lda	#1
		sta	isVoiceChannel
		lda	vec6_lo,x
		sta	songFileOrChanBufOffset_lo,x
		lda	vec6_hi,x
		sta	songFileOrChanBufOffset_hi,x
		jsr	setup_song_ptr
		lda	songFileOrChanBufData
		ora	songFileOrChanBufData+1
		bne	2$
		lda	process_song_data_channel
		jmp	release_resource_unk
2$:		ldx	process_song_data_channel
		lda	songFileOrChanBufData
		sta	vec20_lo,x
		clc
		adc	songFileOrChanBufOffset_lo,x
		sta	songPosPtr_lo,x
		sta	zp:song_ptr
		lda	songFileOrChanBufData+1
		sta	vec20_hi,x
		adc	songFileOrChanBufOffset_hi,x
		sta	songPosPtr_hi,x
		sta	zp:song_ptr+1
		lda	#0xff
		sta	zp:song_y	; y = -1
		cpx	#4
		bcs	7$
		inc	zp:song_y	; y = 0
		cpx	#3
		bne	3$
		jsr	read_set_sid_filter_and_props
		bra	7$
3$:		lda	statusBits1A
		and	BITMASK,x
		beq	4$
		inc	zp:song_y
		bra	7$
4$:		ldy	zp:song_y
		lda	(zp:song_ptr),y
		sta	waveCtrlReg,x
		inc	zp:song_y
		ldy	zp:song_y
		lda	(zp:song_ptr),y
		and	#0x0f
		beq	5$
		lda	SIDReg23
		ora	BITMASK,x
		bra	6$
5$:		lda	SIDReg23
		and	BITMASK_INV,x
6$:		sta	SIDReg23
		ldx	#23
		jsr	sid_write
7$:		ldx	process_song_data_channel
		cpx	#4
		bcs	8$		; y = -1: save_song_pos adds 0
		jsr	save_song_pos
8$:		ldx	process_song_data_channel
		lda	busyChannelBits
		ora	BITMASK,x
		sta	busyChannelBits
		jmp	read_song_chunk

; --- music ------------------------------------------------------------------------------------------------------
setup_song_file_data:
		lda	res_page_music
		sta	zp:mapped
		sta	songFileOrChanBufData
		lda	res_page_music+1
		sta	zp:mapped+1
		sta	songFileOrChanBufData+1
		lda	res_page_music
		cmp	act_res_page_music
		bne	1$
		lda	res_page_music+1
		cmp	act_res_page_music+1
		beq	3$
1$:		lda	res_page_music
		sta	act_res_page_music
		lda	res_page_music+1
		sta	act_res_page_music+1
		ldx	#2
2$:		lda	zp:mapped
		clc
		adc	chanDataOffset_lo,x
		sta	chanFileData_lo,x
		lda	zp:mapped+1
		adc	chanDataOffset_hi,x
		sta	chanFileData_hi,x
		dex
		bpl	2$
3$:		rts

;;; func_3674: X = voice whose music data ended.
func_3674:
		stx	zp:temp
		lda	statusBits1B
		and	BITMASK_INV,x
		sta	statusBits1B
		bne	1$
		lda	#0
		sta	isMusicPlaying
		lda	resID_song
		jsr	safe_unlock_resource
		lda	#3
		jsr	safe_unlock_resource
		lda	#4
		jsr	safe_unlock_resource
		lda	#5
		jsr	safe_unlock_resource
1$:		ldx	zp:temp
		lda	#2
		sta	chanPrio,x
		lda	statusBits1A
		and	BITMASK_INV,x
		sta	statusBits1A
		lda	#0
		sta	phaseBit,x
		jmp	func_4F45

handle_music_buffer:
		lda	#2
		sta	handle_music_buffer_channel
1$:		ldx	handle_music_buffer_channel
		lbmi	2$
		lda	statusBits1A
		and	BITMASK,x
		lbeq	18$
		lda	busyChannelBits
		and	BITMASK,x
		lbne	18$
		jsr	setup_song_file_data
		ldx	handle_music_buffer_channel
		lda	chanFileData_lo,x
		sta	zp:song_ptr
		lda	chanFileData_hi,x
		sta	zp:song_ptr+1
		lda	#0
		sta	music_keep
		sta	music_freq_lo
		sta	music_freq_hi
		sta	music_l1_value
		ldy	#0
		lda	(zp:song_ptr),y
		bne	3$
		ldx	handle_music_buffer_channel
		jsr	func_3674
		lda	isMusicPlaying
		bne	1$
2$:		rts
3$:		cmp	#0xff
		bne	4$
		lda	#1
		sta	music_keep
		bra	5$
4$:		tax
		lda	freq_table_lo,x
		sta	music_freq_lo
		lda	freq_table_hi,x
		sta	music_freq_hi
5$:		ldy	#1
		lda	(zp:song_ptr),y
		sta	zp:temp		; the step byte
		and	#0x7f
		tax
		lda	stepTbl,x
		sta	music_step_lo
		lda	stepTbl+33,x
		sta	music_step_hi
		ldy	#2		; y: next byte
		lda	#0
		sta	zp:temp2	; i
6$:		lda	zp:temp
		bmi	9$		; last command byte
		lda	zp:temp2
		cmp	#2
		bcs	9$
		lda	(zp:song_ptr),y
		iny
		sta	zp:temp
		and	#0x40
		beq	7$
		lda	zp:temp
		and	#0x3f
		sta	music_timer
		bra	8$
7$:		lda	zp:temp
		and	#0x3f
		sta	music_l1_value
8$:		inc	zp:temp2
		bra	6$
9$:		sty	zp:temp2	; y consumed
		ldx	handle_music_buffer_channel
		lda	chanFileData_lo,x
		clc
		adc	zp:temp2
		sta	chanFileData_lo,x
		lda	chanFileData_hi,x
		adc	#0
		sta	chanFileData_hi,x
		lda	chanDataOffset_lo,x
		clc
		adc	zp:temp2
		sta	chanDataOffset_lo,x
		lda	chanDataOffset_hi,x
		adc	#0
		sta	chanDataOffset_hi,x
		lda	chanBuffer_lo,x	; chan_buffer_ptr = chanBuffer of the voice
		sta	zp:chan_buffer_ptr
		lda	chanBuffer_hi,x
		sta	zp:chan_buffer_ptr+1
		lda	music_l1_value
		beq	13$
		asl	a		; offset = word at mapped + l1 * 2 + 12
		clc
		adc	#12
		tay
		lda	(zp:mapped),y
		sta	zp:chan_buffer_src_ptr
		iny
		lda	(zp:mapped),y
		clc
		adc	zp:mapped+1
		sta	zp:chan_buffer_src_ptr+1
		lda	zp:chan_buffer_src_ptr
		clc
		adc	zp:mapped
		sta	zp:chan_buffer_src_ptr
		bcc	10$
		inc	zp:chan_buffer_src_ptr+1
10$:		ldy	#4
		lda	(zp:chan_buffer_src_ptr),y
		ldx	handle_music_buffer_channel
		sta	phaseBit,x
		ldy	#4
11$:		lda	(zp:chan_buffer_src_ptr),y ; five bytes -> chanBuf[15..19]
		pha
		tya
		clc
		adc	#15
		tay
		pla
		sta	(zp:chan_buffer_ptr),y
		tya
		sec
		sbc	#15
		tay
		dey
		bpl	11$
		ldy	#16
12$:		tya			; 17 bytes chan_buffer_src_ptr[5..21] -> chanBuffer[25..41]
		clc
		adc	#5
		tay
		lda	(zp:chan_buffer_src_ptr),y
		pha
		tya
		clc
		adc	#20
		tay
		pla
		sta	(zp:chan_buffer_ptr),y
		tya
		sec
		sbc	#25
		tay
		dey
		bpl	12$
13$:		ldx	handle_music_buffer_channel
		lda	music_keep
		beq	15$
		lda	releasePhase,x
		bne	14$
		ldy	#10
		lda	(zp:chan_buffer_ptr),y
		and	#0xfe
		sta	(zp:chan_buffer_ptr),y
14$:		lda	#1
		sta	releasePhase,x
		bra	17$
15$:		lda	releasePhase,x
		beq	16$
		lda	phaseBit,x
		ldy	#19
		sta	(zp:chan_buffer_ptr),y
		ldy	#10
		lda	(zp:chan_buffer_ptr),y
		ora	#1
		sta	(zp:chan_buffer_ptr),y
16$:		ldy	#11
		lda	music_freq_lo
		sta	(zp:chan_buffer_ptr),y
		iny
		lda	music_freq_hi
		sta	(zp:chan_buffer_ptr),y
		lda	#0
		sta	releasePhase,x
17$:		ldy	#13
		lda	music_step_lo
		sta	(zp:chan_buffer_ptr),y
		iny
		lda	music_step_hi
		sta	(zp:chan_buffer_ptr),y
		ldx	handle_music_buffer_channel
		txa
		clc
		adc	#3
		sta	soundQueue,x
		jsr	process_song_data
		ldx	handle_music_buffer_channel
		txa
		clc
		adc	#3
		sta	soundQueue+4,x
		txa
		clc
		adc	#4
		tax
		jsr	process_song_data
18$:		dec	handle_music_buffer_channel
		jmp	1$

;;; build_step_tbl: A = step.
build_step_tbl:
		sta	zp:temp
		lda	#0
		sta	stepTbl
		sta	stepTbl+33
		lda	zp:temp
		sec
		sbc	#2
		sta	stepTbl+1
		lda	#0
		sbc	#0
		sta	stepTbl+34
		ldx	#2
1$:		lda	stepTbl-1,x
		clc
		adc	zp:temp
		sta	stepTbl,x
		lda	stepTbl+32,x
		adc	#0
		sta	stepTbl+33,x
		inx
		cpx	#33
		bne	1$
		rts

;;; init_music: A = id; the sound is mapped (mapped = its address).
init_music:
		sta	resID_song
		lda	zp:mapped
		sta	res_page_music
		lda	zp:mapped+1
		sta	res_page_music+1
		lda	#1
		sta	initializing
		lda	#0
		sta	soundInQueue
		sta	isMusicPlaying
		sta	intro_position
		sta	intro_position+1
		jsr	reset_player_state
		lda	resID_song
		jsr	lock_resource
		ldy	#5
		lda	(zp:mapped),y
		jsr	build_step_tbl
		ldy	#4
		lda	(zp:mapped),y
		sta	songChannelBits
		ldx	#2
1$:		lda	songChannelBits
		and	BITMASK,x
		beq	2$
		phx
		jsr	func_7eae
		plx
2$:		dex
		bpl	1$
		lda	#1
		sta	isMusicPlaying
		lda	SIDReg23
		and	#0xf0
		sta	SIDReg23
		ldx	#23
		jsr	sid_write
		jsr	handle_music_buffer
		lda	#0
		sta	initializing
		lda	#1
		sta	soundInQueue
		rts

;;; func_7eae: X = voice.
func_7eae:
		stx	zp:temp
		lda	SID_REG_OFFSET+0 ; SONG_CHANNEL_OFFSET = 6 + 2 * voice
		txa
		asl	a
		clc
		adc	#6
		tay
		lda	(zp:mapped),y
		sta	chanDataOffset_lo,x
		sta	zp:word_lo
		iny
		lda	(zp:mapped),y
		sta	chanDataOffset_hi,x
		sta	zp:word_hi
		lda	zp:word_lo
		clc
		adc	zp:mapped
		sta	chanFileData_lo,x
		lda	zp:word_hi
		adc	zp:mapped+1
		sta	chanFileData_hi,x
		lda	#0x19
		sta	vec6_lo+4,x
		lda	#0
		sta	vec6_hi+4,x
		lda	#8
		sta	vec6_lo,x
		lda	#0
		sta	vec6_hi,x
		txa
		clc
		adc	#3
		tay			; resource id of the channel buffer
		lda	#127
		jsr	reserve_channel
		ldx	zp:temp
		lda	statusBits1B
		ora	BITMASK,x
		sta	statusBits1B
		lda	statusBits1A
		ora	BITMASK,x
		sta	statusBits1A
		lda	#0
		sta	waveCtrlReg,x
		rts

; --- sounds -----------------------------------------------------------------------------------------------------
;;; find_less_prio_channels: A = priority.
find_less_prio_channels:
		sta	zp:temp
		lda	#127
		sta	minChanPrio
		lda	#0
		sta	chansWithLowerPrioCount
		ldx	#2
1$:		lda	usedChannelBits
		and	BITMASK,x
		beq	3$
		lda	chanPrio,x
		cmp	zp:temp
		bcs	2$
		inc	chansWithLowerPrioCount
2$:		lda	chanPrio,x
		cmp	minChanPrio
		bcs	3$
		sta	minChanPrio
		stx	minChanPrioIndex
3$:		dex
		bpl	1$
		lda	zp:temp
		cmp	chanPrio+3
		bcc	4$
		lda	#1
		sta	actFilterHasLowerPrio
		rts
4$:		lda	#0
		sta	actFilterHasLowerPrio
		rts

;;; release_resource_by_sound: A = id.
release_resource_by_sound:
		ldx	#1
		stx	var481A
		ldy	#1
		jmp	release_resource

;;; read_vec6_data: X = channel, vec6_offset = offset, A = id.
read_vec6_data:
		pha
		ldy	vec6_offset
		lda	(zp:mapped),y
		sta	vec6_lo,x
		iny
		lda	(zp:mapped),y
		sta	vec6_hi,x
		iny
		sty	vec6_offset
		pla
		sta	soundQueue,x
		rts

;;; init_sound: A = id (mapped). Out A = id, $ff or $fe (none started).
init_sound:
		sta	init_sound_res_id
		lda	#1
		sta	initializing
		lda	isMusicPlaying
		beq	1$
		lda	statusBits1A
		and	#7
		cmp	#7
		bne	1$
		lda	#0
		sta	initializing
		lda	#0xfe
		rts
1$:		ldy	#4
		lda	(zp:mapped),y
		sta	sound_prio
		cmp	#1
		bne	2$
		lda	init_sound_res_id
		sta	bgSoundResID
		lda	#1
		sta	bgSoundActive
2$:		ldy	#5
		lda	(zp:mapped),y
		sta	init_sound_flags
		lda	#0
		sta	requested_channels
		lda	init_sound_flags
		and	#0x40
		bne	4$
		inc	requested_channels
		lda	init_sound_flags
		and	#2
		beq	3$
		inc	requested_channels
3$:		lda	init_sound_flags
		and	#8
		beq	4$
		inc	requested_channels
4$:		lda	init_sound_flags
		and	#0x20
		sta	filter_needed
		lda	#0
		sta	filter_blocked
		lda	filterUsed
		beq	5$
		lda	filter_needed
		beq	5$
		inc	filter_blocked
5$:		lda	filter_blocked
		bne	6$
		lda	freeChannelCount
		cmp	requested_channels
		lbcs	11$
6$:		lda	sound_prio
		jsr	find_less_prio_channels
		lda	freeChannelCount
		clc
		adc	chansWithLowerPrioCount
		cmp	requested_channels
		bcc	10$
		lda	filter_blocked
		beq	7$
		lda	actFilterHasLowerPrio
		beq	10$
7$:		lda	filter_blocked
		beq	8$
		lda	sound_prio
		cmp	chanPrio+3
		bcc	10$
		lda	channelMap+3
		jsr	release_resource_by_sound
8$:		lda	freeChannelCount
		cmp	requested_channels
		bcc	9$
		lda	filter_needed
		beq	11$
		lda	filterUsed
		beq	11$
9$:		lda	sound_prio
		jsr	find_less_prio_channels
		lda	minChanPrio
		cmp	sound_prio
		bcs	10$
		ldx	minChanPrioIndex
		lda	channelMap,x
		jsr	release_resource_by_sound
		bra	8$
10$:		lda	#0
		sta	initializing
		lda	#0xff
		rts
11$:
		lda	init_sound_flags
		and	#0x40
		beq	12$
		ldx	#3
		lda	sound_prio
		ldy	init_sound_res_id
		jsr	reserve_channel
		ldx	#3
		bra	13$
12$:		lda	sound_prio
		ldy	init_sound_res_id
		jsr	reserve_sound_voice
13$:		stx	init_sound_x
		stx	init_sound_x0
		lda	#6
		sta	vec6_offset
		lda	init_sound_flags
		and	#1
		beq	14$
		lda	init_sound_x
		clc
		adc	#4
		sta	init_sound_x
		tax
		lda	init_sound_res_id
		jsr	read_vec6_data
14$:		lda	init_sound_flags
		and	#2
		beq	15$
		lda	sound_prio
		ldy	init_sound_res_id
		jsr	reserve_sound_voice
		stx	init_sound_x
		lda	init_sound_res_id
		jsr	read_vec6_data
15$:		lda	init_sound_flags
		and	#4
		beq	16$
		lda	init_sound_x
		clc
		adc	#4
		sta	init_sound_x
		tax
		lda	init_sound_res_id
		jsr	read_vec6_data
16$:		lda	init_sound_flags
		and	#8
		beq	17$
		lda	sound_prio
		ldy	init_sound_res_id
		jsr	reserve_sound_voice
		stx	init_sound_x
		lda	init_sound_res_id
		jsr	read_vec6_data
17$:		lda	init_sound_flags
		and	#0x10
		beq	18$
		lda	init_sound_x
		clc
		adc	#4
		sta	init_sound_x
		tax
		lda	init_sound_res_id
		jsr	read_vec6_data
18$:		lda	init_sound_flags
		and	#0x20
		beq	19$
		ldx	#3
		lda	sound_prio
		ldy	init_sound_res_id
		jsr	reserve_channel
		ldx	#3
		stx	init_sound_x
		lda	init_sound_res_id
		jsr	read_vec6_data
19$:		ldx	init_sound_x0
		lda	vec6_offset
		sta	vec6_lo,x
		lda	#0
		sta	vec6_hi,x
		lda	init_sound_res_id
		sta	soundQueue,x
		lda	#0
		sta	chanloop,x
		sta	initializing
		lda	#1
		sta	soundInQueue
		lda	init_sound_res_id
		rts

; --- API --------------------------------------------------------------------------------------------------------
;;; start_sound: A = id (sound room mapped).
start_sound:
		sta	start_sound_nr
		cmp	#SNORES
		bne	8$
		lda	isMusicPlaying
		bne	8$
		sta	intro_position	; 0: the count begins (not started again while it plays: map_sound_id)
		sta	intro_position+1
8$:		ldx	#NUM_RES_SLOTS-1
1$:		lda	res_id,x
		cmp	start_sound_nr
		beq	4$
		dex
		bpl	1$
		lda	start_sound_nr
		cmp	num_sounds
		bcs	7$
		asl	a
		tay
		lda	SOUND_FILE + 4,y ; index[nr]
		sta	zp:word_lo
		lda	SOUND_FILE + 5,y
		sta	zp:word_hi
		ora	zp:word_lo
		beq	7$		; absent
		lda	zp:word_hi
		clc
		adc	#.byte1 SOUND_FILE
		sta	zp:word_hi
		ldx	#NUM_RES_SLOTS-1
2$:		lda	res_id,x
		beq	3$
		dex
		bpl	2$
		rts			; ERR_NO_FREE_SOUND_RES_SLOT: the C code stops; the sound is dropped
3$:		lda	start_sound_nr
		sta	res_id,x
		lda	#0
		sta	res_count,x
		txa
		asl	a
		tax
		lda	zp:word_lo
		sta	res_page,x
		lda	zp:word_hi
		sta	res_page+1,x
		bra	5$
4$:		txa
		asl	a
		tax
		lda	res_page,x
		sta	zp:word_lo
		lda	res_page+1,x
		sta	zp:word_hi
5$:		lda	zp:word_lo
		sta	zp:mapped
		lda	zp:word_hi
		sta	zp:mapped+1
		ldy	#4
		lda	(zp:mapped),y
		cmp	#7
		bne	6$
		lda	start_sound_nr
		jmp	init_music
6$:		lda	start_sound_nr
		ldy	#0
		jsr	stop_sound_intern
		lda	start_sound_nr
		jmp	init_sound
7$:		rts

;;; get_sound_status: A = id. Out A = 0/1.
get_sound_status:
		sta	zp:temp
		lda	isMusicPlaying
		beq	1$
		lda	resID_song
		cmp	zp:temp
		bne	1$
		lda	#1
		rts
1$:		ldx	#3
2$:		lda	soundQueue,x
		cmp	zp:temp
		beq	3$
		lda	channelMap,x
		cmp	zp:temp
		beq	3$
		dex
		bpl	2$
		lda	#0
		rts
3$:		lda	#1
		rts

;;; bus_door_sound: private. A = id. Out A = the id to use: the doors of the airport bus (room 3, scripts of the objects 145-147)
;;; have a sound of their own in the C64's scripts, the Amiga's start those of a house door. Not in sound_sid.c.  Clobbers: Y.
BUS_ROOM:	.equ	3
BUS_OBJECT:	.equ	145		; the first of the three
BUS_DOOR:	.equ	47
DOOR_OPENS:	.equ	10
DOOR_CLOSES:	.equ	11
bus_door_sound:
		cmp	#DOOR_OPENS
		beq	1$
		cmp	#DOOR_CLOSES
		bne	3$
1$:		tay
		lda	sound_context_room
		cmp	#BUS_ROOM
		bne	2$
		lda	sound_context_global
		ora	sound_context_object_id+1
		bne	2$
		lda	sound_context_object_id
		sec
		sbc	#BUS_OBJECT
		cmp	#3
		bcs	2$
		lda	#BUS_DOOR
		rts
2$:		tya
3$:		rts

;;; The Amiga has the CashCard sound of Mars and of the shaman in two halves, 5 and 51 (scripts of room 27, script 70). The C64 has one
;;; whole sound, which 5 starts: the start of 51 is dropped. Not in sound_sid.c.
CARD_SECOND_HALF: .equ	51

;;; map_sound_id: A = id, X = flags. Out A = id to play, $ff = none (or 0 with flags $c0).
;;; The driver keeps 3 to 5 for itself. 3 plays 38, which has the same bytes (sound_sid.c: 82, but object 412 starts that one
;;; itself).
;;; Which sounds the numbers of our own stand for (1, 47, 51, 104, 111, 119) is in c65/sound_places.txt.
map_sound_id:
		stx	map_flags
		cmp	#CARD_SECOND_HALF
		bne	22$
		txa
		and	#0xc0
		bne	21$
		lda	#0xff
		rts
21$:		lda	#CARD_SECOND_HALF
22$:		ldx	#38
		cmp	#3
		beq	1$
		ldx	#104
		cmp	#4
		beq	1$
		ldx	#51
		cmp	#5
		bne	2$
1$:		txa
2$:		jsr	bus_door_sound
		sta	map_id
		sta	replace_id
		lda	#0
		sta	wait_frames
		sta	wait_id
		lda	map_id
		cmp	#47
		bne	3$
		lda	sound_context_room
		cmp	#3
		beq	3$
		lda	#0x10
		sta	wait_frames
		lda	#84
		sta	wait_id
		lda	#0xff
		sta	replace_id
3$:		lda	map_flags
		and	#1
		beq	6$
		lda	map_id
		cmp	#95
		bne	6$
		lda	sound_context_global
		beq	5$
		lda	sound_context_script_id
		ldx	#111
		cmp	#78
		beq	4$
		cmp	#135
		beq	4$
		ldx	#119
		cmp	#128
		beq	4$
		ldx	#1
		cmp	#149
		bne	6$
4$:		stx	replace_id
		bra	6$
5$:		lda	sound_context_object_id
		cmp	#.byte0 432
		bne	6$
		lda	sound_context_object_id+1
		cmp	#.byte1 432
		bne	6$
		lda	#119
		sta	replace_id
6$:		lda	map_flags
		and	#0xc0
		beq	8$
		lda	replace_id
		cmp	#0xff
		bne	7$
		lda	#0
		rts
7$:		lda	replace_id
		rts
8$:		lda	map_id
		cmp	#81
		bne	9$
		lda	#81
		jsr	get_sound_status
		beq	9$
		lda	#0x40
		sta	wait_frames
		lda	#81
		sta	wait_id
		lda	#0xff
		sta	replace_id
		bra	11$
9$:		lda	map_id
		cmp	#11
		bne	10$
		lda	#47
		jsr	get_sound_status
		beq	10$
		lda	#0xff
		sta	replace_id
		bra	11$
10$:		lda	map_id
		cmp	#65
		bne	11$
		lda	#47
		jsr	get_sound_status
		beq	11$
		lda	#0x80
		sta	wait_frames
		lda	#47
		sta	wait_id
11$:		lda	wait_frames
		beq	12$
		lda	wait_id
		jsr	get_sound_status
		beq	12$
		dec	wait_frames
		dec	sound_busy	; the handler plays the frame meanwhile
		jsr	irq_wait_vsync
		inc	sound_busy
		bra	11$
12$:		lda	replace_id
		rts

;;; sound_start (c64_start_sound): notes the sound for sound_handle_triggers.
sound_start:
		jsr	sound_script_context
		lda	sound_call_id
		ldx	sound_call_flags
		jsr	map_sound_id
		cmp	#0xff
		beq	3$
		sta	zp:temp
		ldx	#0
1$:		lda	sound_triggers,x
		beq	2$
		inx
		cpx	#NUM_SOUND_SLOTS
		bne	1$
		rts
2$:		lda	zp:temp
		sta	sound_triggers,x
3$:		rts

;;; sound_handle_triggers (c64_sound_handle_play_triggers): starts the noted sounds, frees the slots without a user.
;;; Not in sound_sid.c: FINALE_SOUND. The Amiga's script 66 starts it three times, the C64's once: it plays on under all pictures.
sound_handle_triggers:
		ldx	#0
1$:		stx	trigger_index
		lda	sound_triggers,x
		beq	2$
		cmp	#FINALE_SOUND
		bne	5$
		lda	#FINALE_START
		jsr	get_sound_status
		bne	2$		; stays noted until that has ended: start_sound would refuse it
		lda	#FINALE_SOUND
		jsr	get_sound_status
		bne	6$		; plays: not from its start again
		lda	#FINALE_SOUND
5$:		jsr	start_sound
6$:		ldx	trigger_index
		lda	#0
		sta	sound_triggers,x
2$:		ldx	trigger_index
		inx
		cpx	#6
		bne	1$
		ldx	#NUM_RES_SLOTS-1 ; deactivate slots without users
3$:		lda	res_count,x
		bne	4$
		lda	res_id,x
		beq	4$
		bmi	4$
		lda	#0
		sta	res_id,x
4$:		dex
		bpl	3$
		rts

;;; sound_stop (c64_stop_sound).
sound_stop:
		jsr	sound_script_context
		lda	sound_call_flags
		ora	#0x40		; C64SOUND_FLAG_STPSND
		tax
		lda	sound_call_id
		jsr	map_sound_id
		sta	stop_sound_nr
		ldx	#5
1$:		lda	sound_triggers,x
		cmp	stop_sound_nr
		bne	2$
		lda	#0
		sta	sound_triggers,x
2$:		dex
		bpl	1$
		lda	stop_sound_nr
		cmp	#0xff
		beq	4$
		lda	isMusicPlaying
		beq	3$
		lda	resID_song
		cmp	stop_sound_nr
		bne	3$
		jmp	stop_all_sounds
3$:		lda	stop_sound_nr
		ldy	#1
		jmp	stop_sound_intern
4$:		rts

;;; sound_stop_music (c64_stop_music).
sound_stop_music:
		lda	isMusicPlaying
		beq	1$
		bra	stop_all_sounds
1$:		rts

;;; stop_all_sounds (c64_stop_all_sounds).
stop_all_sounds:
		jsr	reset_player_state
		ldx	#NUM_RES_SLOTS-1
		lda	#0
1$:		sta	res_id,x
		dex
		bpl	1$
		rts

;;; sound_is_playing (c64_sound_is_playing).  Out: A = 0, 1.
;;; A script that asks for 95 means the music that plays, and not the piece that map_sound_id would start for this script: 128 and
;;; object 432 wait for the end of what 78, 135 or 149 has started, and then start their own.
sound_is_playing:
		lda	sound_call_flags
		and	#1		; C64SOUND_FLAG_SCRIPT
		beq	1$
		lda	sound_call_id
		cmp	#SCRIPT_MUSIC
		bne	1$
		lda	isMusicPlaying
		rts
1$:		jsr	sound_script_context
		lda	sound_call_flags
		ora	#0x80		; C64SOUND_FLAG_ISPLYG
		tax
		lda	sound_call_id
		jsr	map_sound_id
		jmp	get_sound_status

;;; sound_music_timer (c64_get_music_timer): one down a call.  Out: A = the timer before.
sound_music_timer:
		lda	music_timer
		beq	1$
		dec	music_timer
1$:		rts

;;; sound_intro_position (c64_get_intro_position).  Out: A = the low byte, sound_call_flags = the high byte.
sound_intro_position:
		lda	isMusicPlaying
		bne	1$
		lda	#SNORES
		jsr	get_sound_status
		cmp	#0
		bne	1$
		lda	#0xff
		sta	sound_call_flags
		rts
1$:		lda	intro_position+1
		sta	sound_call_flags
		lda	intro_position
		rts

;;; sound_mute (c64_mute_sounds): sound_call_id = 0: on. The handler writes the volume also while the game is paused.
sound_mute:
		ldx	#24
		lda	sound_call_id
		beq	1$
		lda	#0
		bra	2$
1$:		lda	SIDReg24
2$:		jmp	sid_write

; --- the frame --------------------------------------------------------------------------------------------------
;;; sound_step (c64_sound_update of sound_sid.c): one frame, the writes to the queue.
		.public	sound_step
sound_step:
		lda	initializing
		lbne	10$
		inc	intro_position
		bne	11$
		inc	intro_position+1
11$:		lda	soundInQueue
		beq	3$
		ldx	#6
1$:		lda	soundQueue,x
		cmp	#0xff
		beq	2$
		phx
		jsr	process_song_data
		plx
2$:		dex
		bpl	1$
		lda	#0
		sta	soundInQueue
3$:		lda	busyChannelBits
		beq	10$
		ldx	#6
4$:		lda	busyChannelBits
		and	BITMASK,x
		beq	5$
		phx
		jsr	update_freq
		plx
5$:		dex
		bpl	4$
		lda	swapPrepared
		beq	7$
		ldx	#0
		ldy	#0
		jsr	swap_vars
		lda	#1
		sta	swapVarLoaded
		ldx	#0
		jsr	update_freq
		ldx	#0
		ldy	#0
		jsr	swap_vars
		lda	pulseWidthSwapped
		beq	6$
		ldx	#4
		ldy	#1
		jsr	swap_vars
		ldx	#4
		jsr	update_freq
		ldx	#4
		ldy	#1
		jsr	swap_vars
6$:		lda	#0
		sta	swapVarLoaded
7$:		ldx	#6
8$:		lda	busyChannelBits
		and	BITMASK,x
		beq	9$
		phx
		jsr	set_sid_wave_ctrl_reg
		plx
9$:		dex
		bpl	8$
		lda	isMusicPlaying
		beq	10$
		jmp	handle_music_buffer
10$:		rts

;;; sound_update: the handler's part, the bank mapped. The writes of the calls since the last frame, then the frames
;;; since the last update: more than one after a call that covered line 252. The second one is played now only if the
;;; first ended early enough, else in the next frame. Paused: no frame.  Clobbers: A, X, Y, Z.
sound_update:
		jsr	sid_flush
		lda	raster_irq_counter
		tax
		sec
		sbc	sound_frame
		stx	sound_frame
		cmp	#MAX_MISSED_FRAMES+1
		bcc	1$
		lda	#MAX_MISSED_FRAMES
1$:		sta	frames_due
		lda	game_paused
		bne	4$
2$:		lda	frames_due
		beq	4$
		jsr	sound_step
		jsr	sid_flush
		dec	frames_due
		beq	4$
		lda	0xd011		; the line now
		bmi	3$
		lda	0xd012
		cmp	#252
		bcs	2$		; 252-255
		bra	5$		; the next picture has begun
3$:		lda	0xd012		; from 256
		cmp	#CATCH_UP_LINE - 256
		bcc	2$
5$:		lda	sound_frame	; the rest stays due
		sec
		sbc	frames_due
		sta	sound_frame
4$:		rts
