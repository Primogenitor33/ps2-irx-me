# Called by the top-level Makefile, which passes GEN, IOP_BIN and IOP_OBJS_DIR.
IOP_OBJS := exports.o main.o imports.o
IOP_INCS += -I../../include -I$(GEN)
all: $(IOP_BIN)
include $(PS2SDK)/Defs.make
include $(PS2SDK)/samples/Makefile.iopglobal
$(IOP_OBJS): $(GEN)/irxme_game.h ../../include/irxme.h ../../include/irxme_shared.h
$(IOP_OBJS_DIR)main.o: $(GEN)/ee_core.h
