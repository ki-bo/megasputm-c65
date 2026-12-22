;;; Random numbers of the C65: no hardware generator, a 16-bit LFSR (taps $b400), 8 steps per
;;; call, the low byte returned. Stirred with the raster line `$d012` and the frame counter at every call; state 0
;;; becomes 1. script.c's random_number (opcode 0x16) calls it under #ifdef C65. Test builds: define RANDOM_FIXED
;;; (state starts at $ace1, no stirring).

		.rtmodel	cpu, "*"

		.extern		raster_irq_counter

		.section	zdata,bss
		.public		random_state		; stirred by the first input event (input.s)
random_state:	.space		2

;;; uint8_t random_byte(void);  Uses: A, X.
		.section	code
		.public		random_byte
random_byte:
#ifndef RANDOM_FIXED
		lda		0xd012			; stir
		eor		raster_irq_counter
		eor		random_state
		sta		random_state
#endif
		lda		random_state		; state 0 becomes 1
		ora		random_state+1
		bne		1$
		inc		random_state
1$:		ldx		#8
2$:		lsr		random_state+1		; Galois step: shift right, taps when a 1 falls out
		ror		random_state
		bcc		3$
		lda		random_state+1
		eor		#0xb4
		sta		random_state+1
3$:		dex
		bne		2$
		lda		random_state
		rts
