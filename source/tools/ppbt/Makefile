# PS Play ppbt (Bluetooth audio helper payload). make PS5_PAYLOAD_SDK=<sdk> -> ppbt.elf
include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk
ELF := ppbt.elf
CFLAGS := -std=gnu11 -O2 -w -I. -Ithird_party/sbc
LDLIBS := -lSceUserService -lSceSystemService
SRCS := main.c capture.c hci.c bt.c sdp.c a2dp.c log.c third_party/sbc/sbc.c third_party/sbc/sbc_primitives.c
all: $(ELF)
$(ELF): $(SRCS)
	$(CC) $(CFLAGS) -o $@ $(SRCS) $(LDFLAGS) -L$(PS5_PAYLOAD_SDK)/target/lib $(LDLIBS)
clean:
	rm -f $(ELF)
