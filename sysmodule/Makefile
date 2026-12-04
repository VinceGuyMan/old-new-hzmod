ROOT      := $(abspath ..)
TC        := $(ROOT)/toolchain
SYSROOT   := $(TC)/sysroot
MAKEROM   := $(TC)/bin/makerom
BUILD     := $(ROOT)/build/sysmodule
OUT_CIA   := $(ROOT)/build/cia/HzMod2026.cia

CC        := arm-none-eabi-gcc
ARCH      := -march=armv6k -mtune=mpcore -mfpu=vfp -mfloat-abi=hard -mtp=soft
CFLAGS    := -O2 -flto $(ARCH) -mword-relocations -ffunction-sections -fdata-sections \
             -Wall -Wextra -D__3DS__ -Iinclude -I$(SYSROOT)/compat -I$(SYSROOT)/include
ASFLAGS   := $(ARCH) -Iinclude -I$(SYSROOT)/include
LDFLAGS   := $(ARCH) -flto -T$(SYSROOT)/lib/3dsx.ld -Wl,--gc-sections -L$(SYSROOT)/lib

C_SRCS    := src/main.c src/codec_tile.c src/net_socu.c src/mcu_led.c src/sys_init.c
S_SRCS    := src/armv6_simd.S
OBJS      := $(patsubst src/%.c,$(BUILD)/%.o,$(C_SRCS)) $(patsubst src/%.S,$(BUILD)/%.o,$(S_SRCS))

.PHONY: all clean

all: $(OUT_CIA)

$(BUILD):
	mkdir -p $(BUILD) $(ROOT)/build/cia

$(BUILD)/%.o: src/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: src/%.S | $(BUILD)
	$(CC) -x assembler-with-cpp $(ASFLAGS) -c $< -o $@

$(BUILD)/HzMod2026.elf: $(OBJS) | $(BUILD)
	$(CC) $(LDFLAGS) -nostartfiles $(SYSROOT)/lib/3dsx_crt0.o $(OBJS) -lctru -lc -lgcc -o $@
	arm-none-eabi-size $@

$(OUT_CIA): $(BUILD)/HzMod2026.elf assets/cia.rsf
	$(MAKEROM) -f cia -o $@ -rsf assets/cia.rsf -target t -elf $< -major 2 -minor 6 -micro 0

clean:
	rm -rf $(BUILD) $(OUT_CIA)
