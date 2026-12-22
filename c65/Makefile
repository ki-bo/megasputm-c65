# C65 build of MEGASPUTM's C. Run from here or through the top Makefile:
#   make c65                  the engine: build/engine.elf, .lst, .lbl, .prg (autoboot image) and the code images
#   make c65_engine_test      the same image with engine_test.c in place of main.c (also c65_display_test, c65_room_test, c65_text_test, c65_input_test),
#                             to run on a C65 from outside; build/<name>.prg, _m0-*.raw, .lbl
# The test sources (engine_test.c, tio.s ...) are not part of this repo: they belong to the tool on the host that loads
# the test images and reads their results. TESTS=DIR names their folder, there is no default.

# RELEASE=1: a release build, without the late-IRQ trap (IRQ_LATE_CHECK, src/c65/irq.s). Release means the engine
# that is played or given away: the trap's code, its record and the host's skip byte are gone, handlers cost 4 cycles
# less (10 at line 252). Development builds (the default, and every test image) have the trap.
RELEASE ?= 0
IRQ_DEFS = $(if $(filter 1,$(RELEASE)),,-DIRQ_LATE_CHECK -DINPUT_TEST)   # INPUT_TEST: the test hooks of input.s

OUT     = build
SPEC    = ..
SRC     = $(SPEC)/src
TESTS  ?=
T       = tools
CALYPSI = /usr/local/lib/calypsi-6502
CLIB    = $(OUT)/clib/clib-45gs02-mega65.a

# MEGASPUTM's flags (its Makefile CC_FLAGS, CC_FLAGS_SPUTM), plus the core and our define.
CC_FLAGS = --core 45gs02 --target=mega65 -O2 -Werror -DC65 --no-cross-call --strong-inline \
           --inline-on-matching-custom-text-section --no-interprocedural-cross-jump
AS_FLAGS = --target=mega65

.PHONY: full engine_test display_test room_test text_test input_test clib flagscheck clean FORCE
.SECONDARY:

flagscheck:
	@grep -q -e '--target=mega65 -O2 -Werror' $(SPEC)/Makefile && \
	 grep -q -e '--no-cross-call --strong-inline --inline-on-matching-custom-text-section --no-interprocedural-cross-jump' $(SPEC)/Makefile \
	  || { echo "MEGASPUTM's compile flags changed: update CC_FLAGS (here, tools/build_unit.py)"; exit 1; }

# the Calypsi runtime through the rewrite tool, with our frame routines (lib/enter.s, lib/stack.s) for the library's
LIBSRC = lib/enter.s lib/stack.s lib/far.s lib/memcpy_far.s lib/memset_far.s lib/initialize_large.s
$(CLIB): $(T)/build_clib.py $(T)/rewrite4510.py $(LIBSRC)
	python3 -I $(T)/build_clib.py $(OUT)/clib $(LIBSRC)
clib: $(CLIB)

# the whole engine: every C unit MEGASPUTM's main needs, our start-up, irq.s and random.s (src/c65/), the memory map
# c65-sputm.scm; units that are not written yet are stubs (link/stubs_later.s)
FULL_C   = actor charset index init inventory main resource script ui_strings util vm walk_box map
FULL_ASM = start irq random dma display strip gfx_rec cel text_bank input
FULL_OBJ = $(FULL_C:%=$(OUT)/full/%.o) $(OUT)/full/gfx_bg.o $(OUT)/full/gfx_obj.o $(OUT)/full/gfx_cmap.o $(OUT)/full/gfx_actor.o $(OUT)/full/gfx_cel.o $(OUT)/full/text.o $(OUT)/full/map_s.o $(FULL_ASM:%=$(OUT)/full/%_s.o) $(OUT)/full/stubs_later.o
C65SCM   = c65-sputm.scm
$(FULL_C:%=$(OUT)/full/%.o): $(OUT)/full/%.o: $(SRC)/%.c $(wildcard $(SRC)/*.h) $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full
$(OUT)/full/gfx_bg.o: $(SRC)/c65/gfx_bg.c $(wildcard $(SRC)/*.h) $(SRC)/c65/gfx_c65.h $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC))
$(OUT)/full/gfx_obj.o: $(SRC)/c65/gfx_obj.c $(wildcard $(SRC)/*.h) $(SRC)/c65/gfx_c65.h $(T)/build_unit.py $(T)/rewrite4510.py $(OUT)/irq_flags
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC)) $(IRQ_DEFS)
$(OUT)/full/gfx_cmap.o: $(SRC)/c65/gfx_cmap.c $(wildcard $(SRC)/*.h) $(SRC)/c65/gfx_c65.h $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC))
$(OUT)/full/gfx_actor.o: $(SRC)/c65/gfx_actor.c $(wildcard $(SRC)/*.h) $(SRC)/c65/gfx_c65.h $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC))
$(OUT)/full/gfx_cel.o: $(SRC)/c65/gfx_cel.c $(wildcard $(SRC)/*.h) $(SRC)/c65/gfx_c65.h $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC))
$(OUT)/full/text.o: $(SRC)/c65/text.c $(wildcard $(SRC)/*.h) $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC))
$(OUT)/full/map_s.o: $(SRC)/map.s
	@mkdir -p $(OUT)/full
	as6502 $(AS_FLAGS) -DC65 -o $@ $<
$(FULL_ASM:%=$(OUT)/full/%_s.o): $(OUT)/full/%_s.o: $(SRC)/c65/%.s
	@mkdir -p $(OUT)/full
	as6502 $(AS_FLAGS) $(IRQ_DEFS) -o $@ $<
# irq.s is built again when RELEASE changes
$(OUT)/irq_flags: FORCE
	@mkdir -p $(OUT)
	@echo "$(IRQ_DEFS)" | cmp -s - $@ || echo "$(IRQ_DEFS)" > $@
$(OUT)/full/irq_s.o $(OUT)/full/input_s.o: $(OUT)/irq_flags
FORCE:
$(OUT)/full/stubs_later.o: link/stubs_later.s
	@mkdir -p $(OUT)/full
	as6502 $(AS_FLAGS) -o $@ $<
FULL_LN = --target=mega65 --rtattr printf=nofloat --rtattr exit=simplified --program-root c65_start --root-symbol=mega65_load_address
$(OUT)/engine.elf: $(CLIB) $(FULL_OBJ) $(C65SCM)
	ln6502 $(FULL_LN) --list-file=$(OUT)/engine.lst -o $@ $(C65SCM) $(FULL_OBJ) $(CLIB)
full: flagscheck $(OUT)/engine.elf
	python3 -I $(T)/check4510.py $(OUT)/engine.elf $(OUT)/engine.lst
	python3 -I $(T)/sections.py $(OUT)/engine.lst
	python3 -I $(T)/labels4510.py $(OUT)/engine.elf $(OUT)/engine.lbl
	python3 -I $(T)/elf_images.py $(OUT)/engine.elf $(OUT)/engine

# test images: the engine image with a test source of $(TESTS) in place of main.c
$(OUT)/full/tio.o: $(TESTS)/tio.s
	@mkdir -p $(OUT)/full
	as6502 $(AS_FLAGS) -o $@ $<
$(OUT)/full/engine_probe.o: $(TESTS)/engine_probe.s
	@mkdir -p $(OUT)/full
	as6502 $(AS_FLAGS) -o $@ $<
$(OUT)/full/%_test.raw.s: $(TESTS)/%_test.c
	@mkdir -p $(OUT)/full
	cd $(TESTS) && cc6502 $(CC_FLAGS) -I$(abspath $(SRC)) --assembly-source $(abspath $@) $*_test.c
$(OUT)/full/%_test.s: $(OUT)/full/%_test.raw.s $(T)/rewrite4510.py
	python3 -I $(T)/rewrite4510.py $< $@
$(OUT)/full/%_test.o: $(OUT)/full/%_test.s
	as6502 $(AS_FLAGS) -o $@ $<
TEST_BASE = $(filter-out $(OUT)/full/main.o,$(FULL_OBJ))
$(OUT)/engine_test.elf:  $(CLIB) $(TEST_BASE) $(OUT)/full/engine_test.o $(OUT)/full/engine_probe.o $(OUT)/full/tio.o $(C65SCM)
$(OUT)/display_test.elf: $(CLIB) $(TEST_BASE) $(OUT)/full/display_test.o $(OUT)/full/tio.o $(C65SCM)
$(OUT)/room_test.elf:    $(CLIB) $(TEST_BASE) $(OUT)/full/room_test.o $(OUT)/full/tio.o $(C65SCM)
$(OUT)/text_test.elf:    $(CLIB) $(TEST_BASE) $(OUT)/full/text_test.o $(OUT)/full/tio.o $(C65SCM)
$(OUT)/input_test.elf:   $(CLIB) $(TEST_BASE) $(OUT)/full/input_test.o $(OUT)/full/tio.o $(C65SCM)
$(OUT)/%_test.elf:
	ln6502 $(FULL_LN) --list-file=$(OUT)/$*_test.lst -o $@ $(C65SCM) $(filter %.o,$^) $(CLIB)
engine_test display_test room_test text_test input_test: %: $(OUT)/%.elf
	python3 -I $(T)/check4510.py $(OUT)/$@.elf $(OUT)/$@.lst
	python3 -I $(T)/labels4510.py $(OUT)/$@.elf $(OUT)/$@.lbl
	python3 -I $(T)/elf_images.py $(OUT)/$@.elf $(OUT)/$@

clean:
	rm -rf $(OUT)
