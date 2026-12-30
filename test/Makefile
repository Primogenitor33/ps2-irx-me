# Called by "make test" with GAME set.
EEP := mips64r5900el-ps2-elf-
T   := ../games/$(GAME)/test
GEN := ../build/$(GAME)/gen
B   := ../build/$(GAME)/test
F   := -std=gnu11 -mabi=eabi -mlong32 -march=r5900 -O2 -G0 -mno-abicalls -fno-pic -ffreestanding -fno-builtin -w -I../include -I$(GEN) -I. -I$(T)
SCEN := $(patsubst scenario_%.c,%,$(notdir $(wildcard scenario_*.c $(T)/scenario_*.c)))
OTHER := $(firstword $(filter-out $(GAME),$(patsubst ../games/%/game.toml,%,$(wildcard ../games/*/game.toml))))
VPATH := .:$(T)
all: $(SCEN:%=$(B)/game_%.elf)
	$(MAKE) -C testplug GAME=$(GAME) OUT=$(abspath $(B))/testplug
	$(MAKE) -C anyplug GAME=$(GAME) OUT=$(abspath $(B))/anyplug
	$(MAKE) -C ../plugins/template GAME=$(OTHER) OUT=$(abspath $(B))/wrong
$(B)/game_%.elf: scenario_%.c game.S mid.S gen_ld.py common_fns.h scenario.h $(T)/fns.h $(GEN)/irxme_game.h ../include/irxme_ee.h
	@mkdir -p $(B)
	python3 gen_ld.py $(GAME) > $(B)/game.ld
	$(EEP)gcc $(F) -c $< -o $(B)/$*.o
	$(EEP)gcc $(F) -c game.S -o $(B)/g.o
	$(EEP)gcc $(F) -c mid.S -o $(B)/m.o
	$(EEP)ld -m elf32lr5900 -T $(B)/game.ld -e game_entry $(B)/g.o $(B)/m.o $(B)/$*.o -o $@
