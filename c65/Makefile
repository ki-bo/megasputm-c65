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

# The picture unit (gfx_picture.c): PICTURE_CHECK=1 makes every picture twice, by the records and whole,
# and composes every pose that is found in the cache again, and stops at a difference (80-100 ms a picture, for tests); PICTURE_WHOLE=1 makes every picture whole, without the records;
# PICTURE_ACTORS_ALL=1 draws every actor in every picture, also one that has not changed.
PICTURE_CHECK ?= 0
PICTURE_WHOLE ?= 0
PICTURE_ACTORS_ALL ?= 0
PICTURE_DEFS = $(if $(filter 1,$(PICTURE_CHECK)),-DPICTURE_CHECK) $(if $(filter 1,$(PICTURE_WHOLE)),-DPICTURE_WHOLE) \
               $(if $(filter 1,$(PICTURE_ACTORS_ALL)),-DPICTURE_ACTORS_ALL)
BUILD_DEFS   = $(IRQ_DEFS) $(PICTURE_DEFS)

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

.PHONY: full disks engine_test display_test room_test text_test input_test clib flagscheck clean FORCE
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
FULL_C   = actor charset diskio index init inventory main resource script ui_strings util vm walk_box map
FULL_ASM = start irq palette random dma display strip gfx_rec cel actor_blit text_bank input f011 res_cache save_disk sound error_screen
FULL_OBJ = $(FULL_C:%=$(OUT)/full/%.o) $(OUT)/full/gfx_bg.o $(OUT)/full/gfx_obj.o $(OUT)/full/gfx_cmap.o $(OUT)/full/gfx_actor.o $(OUT)/full/gfx_picture.o $(OUT)/full/gfx_light.o $(OUT)/full/gfx_cel.o $(OUT)/full/text.o $(OUT)/full/res_cache.o $(OUT)/full/track_buffer.o $(OUT)/full/save_disk.o $(OUT)/full/savegame.o $(OUT)/full/sound_c65.o $(OUT)/full/intro_timing.o $(OUT)/full/sprintf.o $(OUT)/full/map_s.o $(FULL_ASM:%=$(OUT)/full/%_s.o) $(OUT)/full/stubs_later.o
C65SCM   = c65-sputm.scm
$(FULL_C:%=$(OUT)/full/%.o): $(OUT)/full/%.o: $(SRC)/%.c $(wildcard $(SRC)/*.h) $(wildcard $(SRC)/c65/*.h) $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full
$(OUT)/full/gfx_bg.o: $(SRC)/c65/gfx_bg.c $(wildcard $(SRC)/*.h) $(SRC)/c65/gfx_c65.h $(T)/build_unit.py $(T)/rewrite4510.py $(OUT)/irq_flags
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC)) $(BUILD_DEFS)
$(OUT)/full/gfx_obj.o: $(SRC)/c65/gfx_obj.c $(wildcard $(SRC)/*.h) $(SRC)/c65/gfx_c65.h $(T)/build_unit.py $(T)/rewrite4510.py $(OUT)/irq_flags
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC)) $(BUILD_DEFS)
$(OUT)/full/gfx_cmap.o: $(SRC)/c65/gfx_cmap.c $(wildcard $(SRC)/*.h) $(SRC)/c65/gfx_c65.h $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC))
$(OUT)/full/gfx_actor.o: $(SRC)/c65/gfx_actor.c $(wildcard $(SRC)/*.h) $(SRC)/c65/gfx_c65.h $(T)/build_unit.py $(T)/rewrite4510.py $(OUT)/irq_flags
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC)) $(BUILD_DEFS)
$(OUT)/full/gfx_picture.o: $(SRC)/c65/gfx_picture.c $(wildcard $(SRC)/*.h) $(SRC)/c65/gfx_c65.h $(T)/build_unit.py $(T)/rewrite4510.py $(OUT)/irq_flags
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC)) $(BUILD_DEFS)
$(OUT)/full/gfx_light.o: $(SRC)/c65/gfx_light.c $(wildcard $(SRC)/*.h) $(SRC)/c65/gfx_c65.h $(T)/build_unit.py $(T)/rewrite4510.py $(OUT)/irq_flags
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC)) $(BUILD_DEFS)
$(OUT)/full/gfx_cel.o: $(SRC)/c65/gfx_cel.c $(wildcard $(SRC)/*.h) $(SRC)/c65/gfx_c65.h $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC))
$(OUT)/full/res_cache.o: $(SRC)/c65/res_cache.c $(SRC)/c65/res_cache.h $(wildcard $(SRC)/*.h) $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC))
$(OUT)/full/track_buffer.o: $(SRC)/c65/track_buffer.c $(SRC)/c65/track_buffer.h $(wildcard $(SRC)/*.h) $(SRC)/c65/gfx_c65.h $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC))
$(OUT)/full/save_disk.o: $(SRC)/c65/save_disk.c $(SRC)/c65/save_disk.h $(wildcard $(SRC)/*.h) $(SRC)/c65/gfx_c65.h $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC))
$(OUT)/full/savegame.o: $(SRC)/c65/savegame.c $(SRC)/c65/save_disk.h $(wildcard $(SRC)/*.h) $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC))
$(OUT)/full/sound_c65.o: $(SRC)/c65/sound_c65.c $(SRC)/c65/sound_c65.h $(wildcard $(SRC)/*.h) $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC))
$(OUT)/full/intro_timing.o: $(SRC)/c65/intro_timing.c $(SRC)/c65/intro_timing.h $(wildcard $(SRC)/*.h) $(T)/build_unit.py $(T)/rewrite4510.py $(OUT)/irq_flags
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC)) $(BUILD_DEFS)
$(OUT)/full/sprintf.o: $(SRC)/c65/sprintf.c $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full
$(OUT)/full/text.o: $(SRC)/c65/text.c $(wildcard $(SRC)/*.h) $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC))
FULL_OBJ += $(OUT)/full/gfx_help.o
$(OUT)/full/gfx_help.o: $(SRC)/c65/gfx_help.c $(wildcard $(SRC)/*.h) $(SRC)/c65/gfx_c65.h $(T)/build_unit.py $(T)/rewrite4510.py
	python3 -I $(T)/build_unit.py $< $(OUT)/full -I$(abspath $(SRC))
$(OUT)/full/map_s.o: $(SRC)/map.s
	@mkdir -p $(OUT)/full
	as6502 $(AS_FLAGS) -DC65 -o $@ $<
$(FULL_ASM:%=$(OUT)/full/%_s.o): $(OUT)/full/%_s.o: $(SRC)/c65/%.s
	@mkdir -p $(OUT)/full
	as6502 $(AS_FLAGS) $(BUILD_DEFS) -o $@ $<
# what depends on the defines is built again when they change
$(OUT)/irq_flags: FORCE
	@mkdir -p $(OUT)
	@echo "$(BUILD_DEFS)" | cmp -s - $@ || echo "$(BUILD_DEFS)" > $@
$(OUT)/full/irq_s.o $(OUT)/full/input_s.o $(OUT)/full/f011_s.o: $(OUT)/irq_flags
# the save disk's values of the game, for all that include them (the rules above do not see it)
$(OUT)/full/vm.o $(OUT)/full/save_disk.o $(OUT)/full/savegame.o $(OUT)/full/track_buffer.o $(OUT)/full/save_disk_s.o: $(SRC)/c65/save_disk_config.h
FORCE:
$(OUT)/full/stubs_later.o: link/stubs_later.s
	@mkdir -p $(OUT)/full
	as6502 $(AS_FLAGS) -o $@ $<
FULL_LN = --target=mega65 --rtattr printf=nofloat --rtattr exit=simplified --program-root c65_start --root-symbol=mega65_load_address --root-symbol=diskio_init
$(OUT)/engine.elf: $(CLIB) $(FULL_OBJ) $(C65SCM)
	ln6502 $(FULL_LN) --list-file=$(OUT)/engine.lst -o $@ $(C65SCM) $(FULL_OBJ) $(CLIB)
full: flagscheck $(OUT)/engine.elf
	python3 -I $(T)/check4510.py $(OUT)/engine.elf $(OUT)/engine.lst
	python3 -I $(T)/sections.py $(OUT)/engine.lst
	python3 -I $(T)/labels4510.py $(OUT)/engine.elf $(OUT)/engine.lbl
	python3 -I $(T)/elf_images.py $(OUT)/engine.elf $(OUT)/engine

# the game disks, written by the conversion tool: disk 1 = AUTOBOOT.C65 (the boot image, diskio inside), the
# code banks as files M01 ... M1I, our index and its share of the LFL files; disk 2 = the other LFL files; an empty disk for saved games.
#   make c65_disks                          Zak: zak1.d81, zak2.d81, zaksave.d81 (RELEASE as make c65)
#   make c65_disks GAME=mm GAME_LANG=en     Maniac Mansion: mm.d81, mmsave.d81
#   make c65_disks GAMEDATA=DIR DISKS=OUT   of the files in DIR, Amiga or DOS version; the disks go to OUT
# GAME: zak or mm. The engine on the disks is that of this tree, so it must be one for the game. GAME_LANG: en, de or es, none: the version in
# disk1/, disk2/. GAMEDATA: the user's game (default: its folder in gamedata/), the LFL files of the Amiga or DOS version in disk1/, disk2/ (or disk1_en/ ...) or in the folder itself. C64DATA: the D64s of the
# C64 version, if they are not in GAMEDATA (default then: gamedata/zak or gamedata/mm).
GAME      ?= zak
GAME_LANG ?=
GAMES     = $(SPEC)/gamedata
DISKS    ?= $(OUT)
GAMEDATA ?= $(firstword $(wildcard $(GAMES)/$(GAME)_$(GAME_LANG)) $(GAMES)/$(GAME))
C64DATA  ?= $(if $(wildcard $(GAMEDATA)/*.[dD]64),$(GAMEDATA),$(GAMES)/$(GAME))
BANK_FILES = M01:m0-1 M02:m0-2 M03:m0-3 M12:m1-2 M14:m1-4 M15:m1-5 M16:m1-6 M17:m1-7 M18:m1-8 M1I:m1-0i MC0:mc-0
disks: full
	@mkdir -p $(DISKS)
	python3 -I $(T)/make_disks.py --game $(GAME) $(if $(GAME_LANG),--language $(GAME_LANG)) --data $(GAMEDATA) --c64 $(C64DATA) \
	  --file AUTOBOOT.C65=$(OUT)/engine.prg \
	  $(foreach b,$(BANK_FILES),--file $(word 1,$(subst :, ,$(b)))=$(OUT)/engine_$(word 2,$(subst :, ,$(b))).raw) $(DISKS)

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
