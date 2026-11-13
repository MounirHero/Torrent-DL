# PS Play - the shell bridge payloads (Part B foundations). Needs the PS5 payload SDK.
#   make            -> psplay-shell.elf (the injector) + psplay-shellui.sprx (the shell library)
# These run OUTSIDE PS Play: the app sends psplay-shell.elf to the elf loader; it injects the sprx into SceShellUI.
# Based on OnionHEN's libNineS and libonion_proc (GPL-3.0-or-later).
PS5_PAYLOAD_SDK ?= /opt/ps5-payload-sdk
include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk

INJ_SRCS := psplay_shell_inject.c \
            $(wildcard injector/libNineS/src/*.c) \
            $(wildcard injector/libonion_proc/source/*.cpp)
INJ_INC  := -Iinjector -Iinjector/libNineS/include -Iinjector/libonion_proc/include
CFLAGS   := -O2 -Wall -ffreestanding $(INJ_INC)

all: psplay-shell.elf psplay-shellui.sprx

psplay-shell.elf: $(INJ_SRCS)
	$(CC) $(CFLAGS) -T injector/libNineS/linker.x -o $@ $^
	$(PS5_PAYLOAD_SDK)/bin/prospero-strip --strip-all $@

psplay-shellui.sprx: shellui/psplay_shellui.c
	$(CC) -O2 -Wall -fPIC -shared -o $@ $< -lpthread

clean:
	rm -f psplay-shell.elf psplay-shellui.sprx
