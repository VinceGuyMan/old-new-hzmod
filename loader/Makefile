ROOT       := $(abspath ..)
TC         := $(ROOT)/toolchain
SYSROOT    := $(TC)/sysroot
MAKEROM    := $(TC)/bin/makerom
BANNERTOOL := $(TC)/bin/bannertool
BUILD      := $(ROOT)/build/loader
OUT_STD    := $(ROOT)/build/cia/HzLoad2026.cia
OUT_HIMEM  := $(ROOT)/build/cia/HzLoad2026_HIMEM.cia

CC         := arm-none-eabi-gcc
ARCH       := -march=armv6k -mtune=mpcore -mfpu=vfp -mfloat-abi=hard -mtp=soft
CFLAGS     := -O3 $(ARCH) -mword-relocations -ffunction-sections -fdata-sections \
              -Wall -Wextra -D__3DS__ -I$(SYSROOT)/compat -I$(SYSROOT)/include
LDFLAGS    := $(ARCH) -T$(SYSROOT)/lib/3dsx.ld -Wl,--gc-sections -L$(SYSROOT)/lib

SYS_OBJS   := $(BUILD)/mcu_led.o $(BUILD)/sys_init.o

.PHONY: all clean assets

all: $(OUT_STD) $(OUT_HIMEM)

$(BUILD):
	mkdir -p $(BUILD) $(ROOT)/build/cia

assets: $(BUILD)/icon_std.png $(BUILD)/icon_himem.png $(BUILD)/banner_std.png $(BUILD)/banner_himem.png $(BUILD)/chime.wav

$(BUILD)/icon_std.png $(BUILD)/icon_himem.png $(BUILD)/banner_std.png $(BUILD)/banner_himem.png $(BUILD)/chime.wav: assets/gen_assets.py | $(BUILD)
	python3 assets/gen_assets.py $(BUILD)

$(BUILD)/mcu_led.o: ../sysmodule/src/mcu_led.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/sys_init.o: ../sysmodule/src/sys_init.c | $(BUILD)
	$(CC) $(CFLAGS) -DHZ26_LOADER_APP=1 -c $< -o $@

$(BUILD)/main_std.o: src/main.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/main_himem.o: src/main.c | $(BUILD)
	$(CC) $(CFLAGS) -DHZ26_HIMEM=1 -c $< -o $@

$(BUILD)/HzLoad2026.elf: $(BUILD)/main_std.o $(SYS_OBJS)
	$(CC) $(LDFLAGS) -nostartfiles $(SYSROOT)/lib/3dsx_crt0.o $^ -lctru -lc -lgcc -o $@

$(BUILD)/HzLoad2026_HIMEM.elf: $(BUILD)/main_himem.o $(SYS_OBJS)
	$(CC) $(LDFLAGS) -nostartfiles $(SYSROOT)/lib/3dsx_crt0.o $^ -lctru -lc -lgcc -o $@

$(BUILD)/std.smdh: $(BUILD)/icon_std.png
	$(BANNERTOOL) makesmdh -s "Old New HzMod" -l "HzMod 2026 Wireless 3DS Streamer" -p "Old New HzMod" -i $< -o $@

$(BUILD)/himem.smdh: $(BUILD)/icon_himem.png
	$(BANNERTOOL) makesmdh -s "HzLoad 2026 HI" -l "HzMod 2026 HIMEM (80MB) Loader" -p "Old New HzMod" -i $< -o $@

$(BUILD)/std.bnr: assets/banner_std.cgfx $(BUILD)/chime.wav
	$(BANNERTOOL) makebanner -ci assets/banner_std.cgfx -a $(BUILD)/chime.wav -o $@

$(BUILD)/himem.bnr: assets/banner_himem.cgfx $(BUILD)/chime.wav
	$(BANNERTOOL) makebanner -ci assets/banner_himem.cgfx -a $(BUILD)/chime.wav -o $@

$(OUT_STD): $(BUILD)/HzLoad2026.elf $(BUILD)/std.bnr $(BUILD)/std.smdh assets/cia.rsf
	$(MAKEROM) -f cia -o $@ -rsf assets/cia.rsf -target t -exefslogo -elf $< -banner $(BUILD)/std.bnr -icon $(BUILD)/std.smdh -major 2 -minor 7 -micro 6

$(OUT_HIMEM): $(BUILD)/HzLoad2026_HIMEM.elf $(BUILD)/himem.bnr $(BUILD)/himem.smdh assets/cia_himem.rsf
	$(MAKEROM) -f cia -o $@ -rsf assets/cia_himem.rsf -target t -exefslogo -elf $< -banner $(BUILD)/himem.bnr -icon $(BUILD)/himem.smdh -major 2 -minor 7 -micro 6

clean:
	rm -rf $(BUILD) $(OUT_STD) $(OUT_HIMEM)
