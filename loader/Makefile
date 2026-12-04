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

assets: $(BUILD)/icon_std.png $(BUILD)/icon_himem.png $(BUILD)/banner_std.png $(BUILD)/banner_himem.png $(BUILD)/silent.wav

$(BUILD)/icon_std.png $(BUILD)/icon_himem.png $(BUILD)/banner_std.png $(BUILD)/banner_himem.png $(BUILD)/silent.wav: | $(BUILD)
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
	$(BANNERTOOL) makesmdh -s "HzLoad 2026" -l "HzMod 2026 Stream Loader" -p "HzMod 2026" -i $< -o $@

$(BUILD)/himem.smdh: $(BUILD)/icon_himem.png
	$(BANNERTOOL) makesmdh -s "HzLoad 2026 HI" -l "HzMod 2026 HIMEM (80MB) Loader" -p "HzMod 2026" -i $< -o $@

$(BUILD)/std.bnr: $(BUILD)/banner_std.png $(BUILD)/silent.wav
	$(BANNERTOOL) makebanner -i $(BUILD)/banner_std.png -a $(BUILD)/silent.wav -o $@

$(BUILD)/himem.bnr: $(BUILD)/banner_himem.png $(BUILD)/silent.wav
	$(BANNERTOOL) makebanner -i $(BUILD)/banner_himem.png -a $(BUILD)/silent.wav -o $@

$(OUT_STD): $(BUILD)/HzLoad2026.elf $(BUILD)/std.bnr $(BUILD)/std.smdh assets/cia.rsf
	$(MAKEROM) -f cia -o $@ -rsf assets/cia.rsf -target t -exefslogo -elf $< -banner $(BUILD)/std.bnr -icon $(BUILD)/std.smdh -major 2 -minor 6 -micro 0

$(OUT_HIMEM): $(BUILD)/HzLoad2026_HIMEM.elf $(BUILD)/himem.bnr $(BUILD)/himem.smdh assets/cia_himem.rsf
	$(MAKEROM) -f cia -o $@ -rsf assets/cia_himem.rsf -target t -exefslogo -elf $< -banner $(BUILD)/himem.bnr -icon $(BUILD)/himem.smdh -major 2 -minor 6 -micro 0

clean:
	rm -rf $(BUILD) $(OUT_STD) $(OUT_HIMEM)
