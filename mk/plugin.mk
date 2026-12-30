# Include from a plugin Makefile after setting:
#   NAME      output name without .irx
#   OBJS      your IOP objects (default: main.o). imports.lst is picked up too.
#   LIBS      helpers from lib/, for example hostfs
#   ANY_GAME  1 = uses no game address, so one build runs in every game
#   EE_SRC    optional C/asm files for the EE
#   EE_SLOT   which 64 KB at the top of the plugin memory the EE part gets: 0, 1, 2..
#             Plugins used together need different ones.
#   EE_BASE   or give an exact address in IRXME_EE_HEAP..IRXME_EE_HEAP_END
# On the command line: GAME=<id>, OUT=<directory for the results>
ifndef PS2SDK
$(error Set PS2DEV and PS2SDK first, see docs/TOOLCHAIN.md)
endif
IRXME := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))..)
GAME  ?= p3fes
OBJS  ?= main.o
OUT   ?= build/$(GAME)
GAME_DIR := $(IRXME)/games/$(GAME)
GEN   := $(IRXME)/build/$(GAME)/gen
ifeq ($(wildcard $(GAME_DIR)/game.toml),)
$(error Unknown GAME "$(GAME)", there is no $(GAME_DIR)/game.toml)
endif

all:
include $(GEN)/game.mk
$(GEN)/game.mk: $(GAME_DIR)/game.toml $(IRXME)/tools/game.py
	python3 $(IRXME)/tools/game.py $< --out $(GEN)
$(GEN)/irxme_game.h: $(GEN)/game.mk ;

IOP_BIN  := $(OUT)/$(NAME).irx
IOP_OBJS_DIR := $(OUT)/obj/
IOP_OBJS := $(OBJS) $(addsuffix .o,$(LIBS)) imports.o
IOP_INCS += -I$(IRXME)/include -I$(IRXME)/lib -I$(GEN) -I$(GAME_DIR)/include -I$(OUT)
ifeq ($(ANY_GAME),1)
ifneq ($(EE_SRC),)
$(error An EE part has a fixed address, so it can't be built with ANY_GAME)
endif
IOP_CFLAGS += -DIRXME_ANY_GAME
endif

all: $(IOP_BIN)

include $(PS2SDK)/Defs.make
include $(PS2SDK)/samples/Makefile.iopglobal

$(IOP_OBJS): $(GEN)/irxme_game.h $(wildcard $(IRXME)/include/*.h $(IRXME)/lib/*.h $(GAME_DIR)/include/*.h)
$(IOP_OBJS_DIR)%.o: $(IRXME)/lib/%.c
	$(DIR_GUARD)
	$(IOP_C_COMPILE) -c $< -o $@

ifneq ($(EE_SRC),)
EE_SLOT ?= 0
ifndef EE_BASE
EE_BASE := $(shell printf 0x%08X $$(( ($(IRXME_EE_HEAP_END) & ~0xFFFF) - ($(EE_SLOT) + 1) * 0x10000 )))
endif
IOP_CFLAGS += -DEE_BASE=$(EE_BASE)
EEP     := mips64r5900el-ps2-elf-
# -mabi=eabi is what games of the time were built with. The toolchain's default
# (n32) numbers mixed int/float arguments differently and would call game
# functions with their arguments in the wrong registers.
EE_FLAGS := -mabi=eabi -mlong32 -march=r5900 -O2 -G0 -mno-abicalls -fno-pic -ffreestanding \
	-fno-builtin -fno-tree-loop-distribute-patterns -Wall -fno-shrink-wrap -I$(IRXME)/include -I$(GEN) -I$(GAME_DIR)/include -DEE_BASE=$(EE_BASE)
EE_O    := $(addprefix $(OUT)/obj/ee_,$(addsuffix .o,$(basename $(EE_SRC))))

$(EE_O): $(GEN)/irxme_game.h $(IRXME)/tools/align_stack.py
$(OUT)/obj/ee_%.o: %.c
	@mkdir -p $(OUT)/obj
	$(EEP)gcc $(EE_FLAGS) -S $< -o $(@:.o=.raw.s)
	python3 $(IRXME)/tools/align_stack.py $(@:.o=.raw.s) $(@:.o=.s)
	$(EEP)gcc $(EE_FLAGS) -c $(@:.o=.s) -o $@
$(OUT)/obj/ee_%.o: %.S
	@mkdir -p $(OUT)/obj
	$(EEP)gcc $(EE_FLAGS) -c $< -o $@
$(OUT)/obj/payload.elf: $(EE_O)
	$(EEP)ld -m elf32lr5900 -T $(IRXME)/mk/payload.ld --defsym=EE_BASE=$(EE_BASE) \
	  $$($(EEP)readelf -SW $^ | grep -oE '\.at\.[0-9a-fA-F]{8}' | sort -u | sed -E 's/\.at\.(.*)/--section-start=.at.\1=0x\1/') -o $@ $^
$(OUT)/ee_payload.h: $(OUT)/obj/payload.elf $(IRXME)/tools/payload2h.py
	python3 $(IRXME)/tools/payload2h.py $< $@
	$(EEP)nm $< | awk '$$2 ~ /[TDBR]/ { printf "#define EE_%s 0x%su\n", $$3, substr($$1, length($$1)-7) }' >> $@
$(addprefix $(IOP_OBJS_DIR),$(OBJS)): $(OUT)/ee_payload.h
endif

clean:
	rm -rf $(OUT)
.PHONY: all clean
