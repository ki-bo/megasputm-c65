;;; Memory map of MEGASPUTM on the C65 with a 1 MB RAM expansion (REC): the only file of ours with addresses.
;;; Derived from mega65-sputm.scm: chip RAM (128 KB) as there, where the MEGA65 puts things
;;; in chip RAM; what the MEGA65 puts above 128 KB lives in the REC (card offsets below); the MEGA65-only areas
;;; (hypervisor transfer area, screen and colour RAM back buffers, bss_screenram, mod sound) are gone.
;;;
;;; Chip RAM (CPU, bank 0 and the low half of bank 1)
;;;   $0002-$00ff  registers (_Zp), zzpage      $0100-$01ff  stack
;;;   $0200-$1dff  runtime: code, data, switch, cdata (always mapped; far.s, enter.s, stack.s, memcpy_far.s ...);
;;;                loaded in the autoboot image at $2200 and copied here at start-up
;;;   $1e00-$1fff  cel_stage (cel.s): the cel being decoded; its size is STAGE_SIZE there
;;;   $2000-$3fff  code window CS: script, then (mapped by map.s) main_private, diskio, gfx, gfx2, sound
;;;   $4000-$7fff  main code; $8000-$9fff heap block; $a000-$bfff bss_init (temporary, the LFL index), then free (DS window over the resource heap)
;;;   $c000-$e1ff  main_private code image (run in the CS window), cdata_main at $e000
;;;   $e200-$feff  zdata, C stack; $ff00-$ffef test I/O block (tio.s of the test sources); $fff0-$ffff vectors
;;;   $10000-$11fff fdc_buffer (F011 sector buffer), free for gfx; $11770 gfx2 image (empty); $11d80 checksums of the
;;;   disk sides (diskio.c); $12000 diskio (carried in the autoboot image at $6000, copied by c65_start);
;;;   $14000 gfx; $16000 sound (code_sound_sid); $18000 actor drawing, $1a000 cel decoder (code_actor);
;;;   $1c000 text (code_text); $1e000 save disk (code_save); $10200-$1176f input (code_input)
;;; REC (card offsets; CPU $80000 + offset by MAP in half 0, DMA $400000 + offset)
;;;   half 0 (CPUBANK 0): $00000 heap level 1 (64 KB) | $10000 decode work area, $16000 poses | $20000 room cache
;;;   | $34000 object blocks (from $30000 in rooms up to 102 strips) | $40000-$5ffff VIC window (EXVIC, $d0a0 = $04; CPU $c0000,
;;;   DMA $440000): bank A $40000 (even planes, text matrix $40800, fonts $43000 and $43800: $d018 reaches
;;;   16 KB only, strip table), bank B $50000 (odd planes,
;;;   colour data at $5f800, cels) | $60000 SID data,
;;;   $6c000 help screen: code and texts, run from there at $2000, $6e000 its colour data and the game's | $70000 actor scratch
;;;   half 1: $80000-$f5fff heap level 2 | $f6000-$fffff track buffer of the disk
;;; Code takes places as `.sectionStart` of the blocks (card offset = address - $80000; half 1 blocks sit at $100000
;;; here, card offset $80000): c65/lib/far.s (rec_heap_level1, rec_char, fdc_buffer).

(define memories
'(
        ;;;; ***********************
        ;;;; STARTUP AND INIT MEMORY
        ;;;; ***********************

        ; autoboot image: BASIC stub, start-up, runtime copy (relocated by c65_start), init code and data
        (memory autoboot (address (#x1fff . #x7fff))
                (section
                        (autoboot_load_address #x1fff)
                        (c65_basic             #x2001)
                        (runtime_copy          #x2200)
                        (section
                                data_init_table          ; not behind c65_basic: no room there
                                code_init
                                cdata_init
                                data_init
                                               #x4000)
                        (c65_start             #x5e00)   ; SYS 24065 in c65_basic: behind boot_error
                        (diskio_copy           #x6000)   ; the diskio bank, copied to chip $12000 by c65_start (the other banks come from the disk)
                )
        )

        ; temporary memory for init program (will be discarded when init is done)
        (memory bssram-init (address (#xa000 . #xbfff))
                (section
                        bss_init
                )
        )


        ;;;; ***********************
        ;;;; MEMORY LAYOUT OF BANK 0
        ;;;; ***********************

        (memory zeropage (address (#x2 . #xff))  (qualifier zpage)
	        (section (registers (#x2. #x7f)))
                (section zzpage)
        )

        (block stack  (size #x0100))
        (memory stackpage (address (#x100 . #x1ff))
                (section stack)
        )

        ; Memory for the runtime module
        ; The runtime code is relocated to here during startup
        (memory m0-0 (address (#x200 . #x1dff))
                (scatter-to runtime_copy)
                (section
                        (code              #x0200)   ; first: start.s copies the runtime to the start of this section
                        data
                        switch
                        cdata
                )
        )

        ; the cel being decoded (cel.s, STAGE_SIZE): a memory of its own, as the runtime above is loaded and this is not.
        ; For another size change STAGE_SIZE, the start here and the end of m0-0
        (memory cel-stage (address (#x1e00 . #x1fff))
                (section cel_stage_bss)
        )

        ; memory m0-1 for script module
        (memory m0-1 (address (#x2000 . #x3fff))
                (section
                        code_script
                        cdata_script
                        data_script
                )
        )

        ; memory m0-2 for main program (loaded after init is done)
        (memory m0-2 (address (#x4000 . #x7fff))
                (section
                        code_main
                        data_main
                )
        )

        ; memory for the heap (a000-bfff: DS window, nothing of ours is placed there)
        (block heap   (size #x2000))
        (memory bss_main_lo (address (#x8000 . #x9fff))
                (section
                        (heap              #x8000)
                )
        )

        ; memory for main program bss data and soft stack, test I/O block above (tio.s of the test sources)
        (block cstack (size #x0500))
        (memory bss_main_hi (address (#xe200 . #xfeff))
                (section
                        zdata
                        cstack
                )
        )
        (memory tio (address (#xff00 . #xffef))
                (section tio)
        )


        ;;;; *************************************
        ;;;; MEMORY DEFINITIONS FOR BANKED MODULES
        ;;;; *************************************

        ;;;; **** BANKED MEMORY code_main_private ****

        (memory main_private (address (#x2000 . #x3fff))
                (scatter-to bank0_c000)
                (section
                        code_main_private
                        cdata_main_private
                        data_main_private
                )
        )

        ;;;; **** BANKED MEMORY input: input_update, gfx_update_cursor, key tables; the vblank handler maps it ****

        (memory banked-code-9 (address (#x2000 . #x356f))   ; 5488 bytes: chip $10200-$1176f
                (scatter-to bank1_0200)
                (section
                        code_input
                        cdata_input
                        data_input
                )
        )

        ;;;; **** BANKED MEMORY gfx2 ****

        (memory banked-code-0 (address (#x3770 . #x3d7f))
                (scatter-to bank1_1770)
                (section
                        code_gfx2
                        cdata_gfx2
                        data_gfx2
                )
        )

        ;;;; **** BANKED MEMORY diskio ****

        (memory banked-code-1 (address (#x2000 . #x3fff))
                (scatter-to diskio_copy)
                (placement-group diskio-bits
                        (section
                                code_diskio
                                cdata_diskio
                                data_diskio
                        )
                )
                (placement-group diskio-nobits
                        (section bss_diskio)
                )
        )

        ;;;; **** BANKED MEMORY gfx ****

        (memory banked-code-2 (address (#x2000 . #x3fff))
                (scatter-to bank1_4000)
                (placement-group gfx-bits
                        (section
                                code_gfx
                                cdata_gfx
                                data_gfx
                        )
                )
                (placement-group gfx-nobits
                        (section bss_gfx)
                )
        )

        ;;;; **** BANKED MEMORY actor cels: the drawing; the next bank has the decoder and the cel cache ****

        (memory banked-code-6 (address (#x2000 . #x3fff))
                (scatter-to bank1_8000)
                (placement-group actor-bits
                        (section
                                code_actor
                                cdata_actor
                                data_actor
                        )
                )
                (placement-group actor-nobits
                        (section bss_actor)
                )
        )

        (memory banked-code-7 (address (#x2000 . #x3fff))
                (scatter-to bank1_a000)
                (placement-group actor2-bits
                        (section
                                code_actor2
                                cdata_actor2
                                data_actor2
                        )
                )
                (placement-group actor2-nobits
                        (section bss_actor2)
                )
        )

        ;;;; **** BANKED MEMORY text: dialog, sentence, verbs, inventory ****

        (memory banked-code-8 (address (#x2000 . #x3fff))
                (scatter-to bank1_c000)
                (section
                        code_text
                        cdata_text
                        data_text
                )
        )

        ;;;; **** BANKED MEMORY save disk: files on the save disk, check of a saved game ****

        (memory banked-code-10 (address (#x2000 . #x3fff))
                (scatter-to bank1_e000)
                (placement-group save-bits
                        (section
                                code_save
                                cdata_save
                                data_save
                        )
                )
                (placement-group save-nobits
                        (section bss_save)
                )
        )

        ;;;; **** BANKED MEMORY help screen: in the REC ****

        (memory banked-code-11 (address (#x2000 . #x3fff))
                (scatter-to bank_rec_help)
                (section
                        code_gfx_helpscreen
                        cdata_gfx_helpscreen
                        data_gfx_helpscreen
                )
        )

        ;;;; **** BANKED MEMORY sound (SID only) ****

        (memory banked-code-5 (address (#x2000 . #x3fff))
                (scatter-to bank1_6000_sid)
                (placement-group sound-sid-bits
                        (section
                                code_sound_sid
                                data_sound_sid
                                cdata_sound_sid
                        )
                )
                (placement-group sound-sid-nobits
                        (section bss_sound_sid)
                )
        )

        ;;;; ********************************************
        ;;;; MEMORY HOLDING BANKED MODULES IN UPPER BANKS
        ;;;; ********************************************

        ; memory holding code_main_private section (will be mapped to 0x2000 during execution)
        (memory m0-3 (address (#xc000 . #xe1ff))
                (section
                        (bank0_c000 #xc000)
                        (cdata_main #xe000)
                )
        )

        ; F011 sector buffer in chip RAM
        (block fdc_buffer (size #x0200))
        (memory m1-0-bss (address (#x10000 . #x101ff))
                (section
                        (fdc_buffer #x10000)
                )
        )

        (memory m1-0i (address (#x10200 . #x1176f))
                (section bank1_0200)
        )

        (memory m1-0 (address (#x11770 . #x11d7f))
                (section bank1_1770)
        )

        ; the checksums of the disk sides from the index: 2 disks, 160 sides, 2 bytes (diskio.c, side_checksum_table)
        (block side_checksum_table (size #x0280))
        (memory m1-0c (address (#x11d80 . #x11fff))
                (section
                        (side_checksum_table #x11d80)
                )
        )

        (memory m1-2 (address (#x14000 . #x15fff))
                (section bank1_4000)
        )

        (memory m1-4 (address (#x16000 . #x17fff))
                (section bank1_6000_sid)
        )

        (memory m1-5 (address (#x18000 . #x19fff))
                (section bank1_8000)
        )

        (memory m1-6 (address (#x1a000 . #x1bfff))
                (section bank1_a000)
        )

        (memory m1-7 (address (#x1c000 . #x1dfff))
                (section bank1_c000)
        )

        (memory m1-8 (address (#x1e000 . #x1ffff))
                (section bank1_e000)
        )


        ;;;; ***********************************************************
        ;;;; REC (memories only name the places: no bytes are loaded here)
        ;;;; Addresses are CPU addresses of the half 0 window ($80000 + card offset); half 1 at $100000 for its offset $80000.
        ;;;; ***********************************************************

        (block rec_heap_level1  (size #x10000))
        (block rec_decode       (size #x10000))
        (block rec_room_cache   (size #x14000))
        (block rec_objects      (size #x0c000))
        (block rec_vic_a        (size #x0e000))
        (block rec_char         (size #x01000))
        (block rec_vic_a_top    (size #x01000))
        (block rec_vic_b        (size #x10000))
        (block rec_sid_data     (size #x0c000))
        (block rec_help_colours (size #x01000))
        (block rec_actor_scratch (size #x10000))
        (block rec_heap_level2  (size #x76000))
        (block rec_track_buffer (size #x0a000))
        (memory rec_half0 (address (#x80000 . #xebfff))
                (section
                        (rec_heap_level1   #x80000)
                        (rec_decode        #x90000)
                        (rec_room_cache    #xa0000)
                        (rec_objects       #xb4000)
                        (rec_vic_a         #xc0000)
                        (rec_char          #xce000)
                        (rec_vic_a_top     #xcf000)
                        (rec_vic_b         #xd0000)
                        (rec_sid_data      #xe0000)
                )
        )
        ; the help screen: the one code bank in the REC, run from there (MAP half 0)
        (memory mc-0 (address (#xec000 . #xedfff))
                (section bank_rec_help)
        )
        (memory rec_half0_top (address (#xee000 . #xfffff))
                (section
                        (rec_help_colours  #xee000)
                        (rec_actor_scratch #xf0000)
                )
        )
        ; half 1 is reached by DMA only: its addresses repeat those of half 0 in this file
        (memory rec_half1 (address (#x100000 . #x17ffff))
                (section
                        (rec_heap_level2   #x100000)
                        (rec_track_buffer  #x176000)
                )
        )
))
