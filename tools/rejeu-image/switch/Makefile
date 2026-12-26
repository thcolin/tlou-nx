# make            rejeu.nro, deko3d normal, pour les mesures
# make DEBUG=1    rejeu-debug.nro, deko3d avec vérifications
ifeq ($(strip $(DEVKITPRO)),)
$(error DEVKITPRO absent)
endif
include $(DEVKITPRO)/libnx/switch_rules
APP_TITLE := Rejeu d'une image TLOU
APP_AUTHOR := thcolin
APP_VERSION := 1
OLYMPUS ?= olympus
NOM := rejeu$(if $(DEBUG),-debug)
O := obj$(if $(DEBUG),-debug)
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS := -g -Wall -O2 -ffunction-sections $(ARCH) -D__SWITCH__ -I$(OLYMPUS)/switch/include -I$(LIBNX)/include -I$(PORTLIBS)/include
LDFLAGS := -specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,-Map,$(NOM).map
$(NOM).nro: $(NOM).elf $(NOM).nacp
	elf2nro $< $@ --icon=$(LIBNX)/default_icon.jpg --nacp=$(NOM).nacp
NUS := plein.vert lisser.frag catmull.frag agrandir.frag
$(O)/%.dksh: shaders/%
	@mkdir -p $(O)
	uam -s $(patsubst .%,%,$(suffix $*)) -o $@ $<
$(O)/shaders.s: $(NUS:%=$(O)/%.dksh)
	bin2s -a 8 -H $(O)/shaders.h $^ > $@
$(O)/shaders.o: $(O)/shaders.s
	$(CC) $(ARCH) -c $< -o $@
$(NOM).elf: $(O)/rejeu.o $(O)/clocks_nx.o $(O)/shaders.o
	$(CXX) $(LDFLAGS) $^ -L$(PORTLIBS)/lib -L$(LIBNX)/lib -ldeko3d$(if $(DEBUG),d) -lz -lnx -lm -o $@
$(O)/rejeu.o: rejeu.cpp ../commun/format.h ../commun/srt.h $(O)/shaders.s
	@mkdir -p $(O)
	$(CXX) $(CFLAGS) -I$(O) -std=gnu++20 -fno-rtti -fno-exceptions -c $< -o $@
$(O)/clocks_nx.o: $(OLYMPUS)/switch/source/clocks_nx.c
	@mkdir -p $(O)
	$(CC) $(CFLAGS) -w -c $< -o $@
