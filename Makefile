# make                 build for the default game into dist/<game>/
# make GAME=<id>       another game from games/
# make test            build and test one game;  make test-all  every game
ifndef PS2SDK
$(error Set PS2DEV and PS2SDK first, see docs/TOOLCHAIN.md)
endif
GAME  ?= p3fes
GAMES := $(notdir $(patsubst %/game.toml,%,$(wildcard games/*/game.toml)))
ifeq ($(filter $(GAME),$(GAMES)),)
$(error Unknown GAME "$(GAME)". Available: $(GAMES))
endif
B    := build/$(GAME)
GEN  := $(B)/gen
ROOT := $(CURDIR)
EEP  := mips64r5900el-ps2-elf-
EEF  := -march=r5900 -O2 -G0 -mno-abicalls -fno-pic -ffreestanding -fno-builtin \
	-fno-tree-loop-distribute-patterns -Wall -Wextra -Iinclude -I$(GEN)
# plugins/* are for every game; one in games/<id>/plugins wins over its namesake
GAME_PLUGINS := $(patsubst %/Makefile,%,$(wildcard games/$(GAME)/plugins/*/Makefile))
PLUGIN_DIRS  := $(GAME_PLUGINS) $(filter-out $(addprefix plugins/,$(notdir $(GAME_PLUGINS))),\
	$(patsubst %/Makefile,%,$(wildcard plugins/*/Makefile)))
DIST := dist/$(GAME)

all: dist
ifeq ($(filter clean all-games test-all,$(MAKECMDGOALS)),)
include $(GEN)/game.mk
endif
$(GEN)/game.mk: games/$(GAME)/game.toml tools/game.py
	python3 tools/game.py $< --out $(GEN)
$(GEN)/irxme_game.h: $(GEN)/game.mk ;

NEUTRINO := $(if $(IRXME_NEUTRINO),$(B)/neutrino/config/irxme-$(GAME).toml)
PNACH := $(B)/$(GAME_CRC).IrxLoader.pnach $(if $(IRXME_LATE_TRIGGER),$(B)/$(GAME_CRC).IrxLoaderLate.pnach)
loader: $(PNACH) $(NEUTRINO)
# For a console: see docs/HARDWARE.md
$(B)/loader_hw.bin: LF := -DTRIGGER=$(IRXME_TRIGGER) -DPRELOADED
$(B)/neutrino/config/irxme-$(GAME).toml: $(B)/loader_hw.bin loader/make_neutrino.py games/$(GAME)/game.toml
	@mkdir -p $(@D)
	python3 loader/make_neutrino.py games/$(GAME)/game.toml $< $<.elf $@
irxmefs: $(GEN)/irxme_game.h
	$(MAKE) -C hw/irxmefs GAME=$(GAME) OUT=$(ROOT)/$(B)/irxmefs
$(B)/loader.bin: LF := -DTRIGGER=$(IRXME_TRIGGER)
$(B)/loader_late.bin: LF := -DTRIGGER=$(IRXME_LATE_TRIGGER)
$(B)/loader.bin $(B)/loader_late.bin $(B)/loader_hw.bin: loader/loader.S loader/loader.ld include/irxme_shared.h $(GEN)/irxme_game.h
	$(EEP)gcc $(EEF) $(LF) -nostdlib -Wl,-T,loader/loader.ld -Wl,--defsym=LOADER_BASE=$(IRXME_EE_LOADER) $< -o $@.elf
	$(EEP)objcopy -O binary $@.elf $@
$(B)/$(GAME_CRC).IrxLoader.pnach: $(B)/loader.bin loader/make_pnach.py
	python3 loader/make_pnach.py games/$(GAME)/game.toml $< $@ IrxLoader \
	  "Loads host:irxme/$(GAME)/irxme.irx when the game loads its first module."
$(B)/$(GAME_CRC).IrxLoaderLate.pnach: $(B)/loader_late.bin loader/make_pnach.py
	python3 loader/make_pnach.py games/$(GAME)/game.toml $< $@ IrxLoaderLate \
	  "Fallback that starts later in the boot. Do not enable together with IrxLoader."

$(GEN)/ee_core.h: core/ee/core.c core/ee/asm.S core/ee/frame.h core/ee/core.ld include/irxme_shared.h \
		$(GEN)/irxme_game.h tools/bin2h.py
	$(EEP)gcc $(EEF) -nostdlib -Wl,-T,core/ee/core.ld -Wl,--defsym=CORE_BASE=$(IRXME_EE_CORE),--defsym=CORE_END=$(IRXME_EE_CORE_END) \
	  core/ee/asm.S core/ee/core.c -o $(B)/ee_core.elf
	$(EEP)objcopy -O binary $(B)/ee_core.elf $(B)/ee_core.bin
	python3 tools/bin2h.py $(B)/ee_core.bin $@ ee_core
core: $(GEN)/ee_core.h
	$(MAKE) -C core/iop GEN=$(ROOT)/$(GEN) IOP_BIN=$(ROOT)/$(B)/core/irxme.irx IOP_OBJS_DIR=$(ROOT)/$(B)/core/obj/
plugins: $(GEN)/irxme_game.h
	set -e; for p in $(PLUGIN_DIRS); do $(MAKE) -C $$p GAME=$(GAME) OUT=$(ROOT)/$(B)/plugins/$$(basename $$p); done

dist: loader core plugins $(if $(NEUTRINO),irxmefs)
	mkdir -p $(DIST)/patches $(DIST)/next_to_game/irxme/$(GAME)
	cp $(PNACH) $(DIST)/patches/
	cp $(B)/core/irxme.irx $(foreach p,$(notdir $(PLUGIN_DIRS)),$(B)/plugins/$p/$p.irx) $(DIST)/next_to_game/irxme/$(GAME)/
	cp $(firstword $(wildcard games/$(GAME)/plugins.txt) plugins/plugins.txt) $(DIST)/next_to_game/irxme/$(GAME)/plugins.txt
ifneq ($(NEUTRINO),)
	mkdir -p $(DIST)/neutrino/config $(DIST)/neutrino/modules
	cp $(NEUTRINO) $(DIST)/neutrino/config/
	cp $(B)/irxmefs/irxmefs.irx $(DIST)/neutrino/modules/irxmefs.irx
	cp $(B)/core/irxme.irx $(DIST)/neutrino/modules/irxme-$(GAME).irx
endif

test: dist
	$(MAKE) -C test GAME=$(GAME)
	python3 test/sim.py $(GAME) $(if $(REF),--ref $(REF))
all-games:
	set -e; for g in $(GAMES); do $(MAKE) GAME=$$g; done
test-all:
	python3 test/test_game.py
	set -e; for g in $(GAMES); do $(MAKE) test GAME=$$g; done
clean:
	rm -rf build dist
.PHONY: all dist irxmefs loader core plugins test all-games test-all clean
