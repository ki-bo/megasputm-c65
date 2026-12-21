;;; Virtual stack pointer helpers of the Calypsi C runtime for the C65 (replaces stack.o of clib-45gs02-mega65.a).
;;; The library's stack.s with php/sei/plp removed: no interrupt handler touches _Vsp.
;;; Interface unchanged. The library's own header text follows in the original comments.

              .rtmodel version, "1"
              .rtmodel cpu, "*"

              .extern _Vsp, _Vfp, _Zp


;;; ***************************************************************************
;;;
;;; _DecVsp - reserve space on the simulated stack
;;; _DecVspY0 - same as _DecVsp, but also clear Y register
;;;
;;; A - negated number of bytes to reserve - 1
;;;
;;; ***************************************************************************

              .public _DecVspY0, _DecVsp
              .section code
_DecVspY0:    ldy     #0
_DecVsp:      clc
              adc     zp:_Vsp       ; decrement stack pointer
              sta     zp:_Vsp
              bcs     1$
              dec     zp:_Vsp+1
1$:              rts


;;; ***************************************************************************
;;;
;;; _IncVsp - drop elements from simulated stack
;;;
;;; A is preserved as it may contain the return value.
;;;
;;; Y - number of bytes to drop - 1
;;;
;;; ***************************************************************************

              .public _IncVsp
              .section code
_IncVsp:      pha
              tya
              sec
              adc     zp:_Vsp       ; increment stack pointer
              sta     zp:_Vsp
              bcc     1$
              inc     zp:_Vsp+1
1$:              pla
              rts


;;; ***************************************************************************
;;;
;;; _DecVsp16 - reserve space on the simulated stack
;;;
;;; Y:A - negated number of bytes to reserve
;;;
;;; ***************************************************************************

              .public _DecVsp16
              .section code
_DecVsp16:    clc
              adc     zp:_Vsp       ; decrement stack pointer
              sta     zp:_Vsp
              tya
              adc     zp:_Vsp+1
              sta     zp:_Vsp+1
              rts


;;; ***************************************************************************
;;;
;;; _IncVsp16 - drop elements from simulated stack
;;;
;;; A is preserved as it may contain the return value.
;;;
;;; Y:X - number of bytes to drop
;;;
;;; ***************************************************************************

              .public _IncVsp16
              .section code
_IncVsp16:    pha
              txa
              clc
              adc     zp:_Vsp       ; increment stack pointer
              sta     zp:_Vsp
              tya
              adc     zp:_Vsp+1
              sta     zp:_Vsp+1
1$:              pla
              rts


;;; ***************************************************************************
;;;
;;; _LoadVspEA - load a stack effective address
;;;
;;; X - zero page destination
;;; A - stack offset
;;;
;;; ***************************************************************************

              .public _LoadVspEA
              .section code
_LoadVspEA:   clc
              adc     zp:_Vsp
              sta     0,x
              lda     zp:_Vsp+1
              adc     #0
              sta     1,x
              rts


;;; ***************************************************************************
;;;
;;; _LoadVfpEA - load a stack effective address
;;;
;;; X - zero page destination
;;; A - stack offset
;;;
;;; ***************************************************************************

              .public _LoadVfpEA
              .section code
_LoadVfpEA:   clc
              adc     zp:_Vfp
              sta     0,x
              lda     zp:_Vfp+1
              adc     #0
              sta     1,x
              rts


;;; ***************************************************************************
;;;
;;; _AllocStackVLA - reserve stack for VLA
;;;
;;; This is used allocate stack dynamically for a VLA.
;;;
;;; In: zp16_0 - the amount to allocate on _Vsp
;;;
;;; Out: _Vsp - updated to point to the newly allocated area
;;;
;;; ***************************************************************************

              .section code
              .public _AllocStackVLA
_AllocStackVLA:
              sec
              lda     _Vsp
              sbc     _Zp
              sta     _Vsp
              lda     _Vsp+1
              sbc     _Zp+1
              sta     _Vsp+1
              rts


;;; ***************************************************************************
;;;
;;; _DeallocStackVLA - deallocate a VLA
;;;
;;; This is used deallocate stack dynamically when dropping a VLA.
;;;
;;; In: zp16_0 - the size of the  VLA
;;;
;;; Out: _Vsp - updated
;;;
;;; ***************************************************************************

              .section code
              .public _DeallocStackVLA
_DeallocStackVLA:
              clc
              lda     _Vsp
              adc     _Zp
              sta     _Vsp
              lda     _Vsp+1
              adc     _Zp+1
              sta     _Vsp+1
              rts
