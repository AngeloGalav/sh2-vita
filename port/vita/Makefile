# The build: the game (../source) and its Vita side (../source/vita, on vitaGL and the Sce*
# libraries). Run through build.sh, which supplies VitaSDK in Docker.

ifeq ($(strip $(VITASDK)),)
$(error "VITASDK is not set: run port/vita/build.sh")
endif

TARGET    := sh2vita
TITLE     := Silent Hill 2
TITLE_ID  := SHIL00002
# the LiveArea's APP_VER from the repository's VERSION: 0.1.0 is 00.10, 1.2.3 is 01.23
VERSION   := $(shell awk -F. '{ printf "%02d.%d%d", $$1, $$2, $$3 }' ../../VERSION)
# the whole VERSION (0.1.0-alpha.2) for the title screen's corner (titlemenu.c)
FULL_VER  := $(shell tr -d '[:space:]' < ../../VERSION)

PREFIX    := arm-vita-eabi
CC        := $(PREFIX)-gcc
# RELEASE=1: without the developer's pages (optmenu.h DEV_PAGES)
RELEASE   ?=
BUILD     := build

SRC       := $(wildcard ../source/*.c) $(wildcard ../source/vita/*.c) $(wildcard ../source/game/view/*.c)
OBJS      := $(patsubst ../source/%.c,$(BUILD)/game/%.o,$(SRC))

CFLAGS    := -O2 -g -Wall -Wno-unused-function -ffast-math -fno-strict-aliasing \
             -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -mthumb \
             -ffunction-sections -fdata-sections \
             -D__vita__ -DSH2_VITA -DSH2_VERSION=\"$(FULL_VER)\" $(if $(RELEASE),-DSH2_RELEASE) \
             -Ideps/vitagl/include -I../source -MMD -MP

LIBS      := -lvitaGL -lvitashark -lSceShaccCgExt -lmathneon -ltaihen_stub \
             -lSceShaccCg_stub -lSceKernelDmacMgr_stub -lSceGxm_stub -lSceDisplay_stub \
             -lSceCtrl_stub -lSceAudio_stub -lSceAppMgr_stub -lSceAppUtil_stub \
             -lSceCommonDialog_stub -lSceSysmodule_stub -lScePower_stub -lSceIme_stub \
             -lSceRtc_stub -lSceLibKernel_stub -lSceKernelThreadMgr_stub -lstdc++ -lpthread -lm -lc

# main runs on a thread of its own with a larger stack (vita/sys.c)
LDFLAGS   := -Ldeps/vitagl -Wl,-q -Wl,--gc-sections \
             -Wl,--wrap=main

all: $(TARGET).vpk

$(TARGET).vpk: eboot.bin $(BUILD)/param.sfo $(wildcard sce_sys/*.png sce_sys/livearea/contents/*)
	vita-pack-vpk -s $(BUILD)/param.sfo -b eboot.bin \
	  -a sce_sys/icon0.png=sce_sys/icon0.png \
	  -a sce_sys/pic0.png=sce_sys/pic0.png \
	  -a sce_sys/livearea/contents/bg.png=sce_sys/livearea/contents/bg.png \
	  -a sce_sys/livearea/contents/startup.png=sce_sys/livearea/contents/startup.png \
	  -a sce_sys/livearea/contents/template.xml=sce_sys/livearea/contents/template.xml $@

eboot.bin: $(TARGET).velf
	vita-make-fself -c $< $@

$(TARGET).velf: $(TARGET).elf
	vita-elf-create $< $@

$(TARGET).elf: $(OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) $^ $(LIBS) -o $@

$(BUILD)/param.sfo: ../../VERSION
	@mkdir -p $(BUILD)
	vita-mksfoex -s TITLE_ID=$(TITLE_ID) -s APP_VER=$(VERSION) -d ATTRIBUTE2=12 "$(TITLE)" $@

$(BUILD)/game/%.o: ../source/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

check:
	@for f in $(SRC); do $(CC) $(CFLAGS) -fsyntax-only $$f 2>&1; done | grep -E 'error|warning: implicit' | sort | uniq -c | sort -rn

clean:
	rm -rf $(BUILD) $(TARGET).elf $(TARGET).velf eboot.bin $(TARGET).vpk

.PHONY: all clean check
-include $(OBJS:.o=.d)

# everything again when RELEASE changes, so that no object of the other kind stays in
FLAVOUR   := $(if $(RELEASE),release,dev)
ifneq ($(shell cat $(BUILD)/flavour 2>/dev/null),$(FLAVOUR))
$(shell mkdir -p $(BUILD) && echo $(FLAVOUR) > $(BUILD)/flavour)
endif
$(OBJS): $(BUILD)/flavour

# the title screen shows VERSION: rebuild it when VERSION changes
$(BUILD)/game/titlemenu.o: ../../VERSION
