# Le banc et les variantes déjà compilées par variante.sh.
ifeq ($(strip $(DEVKITPRO)),)
$(error DEVKITPRO absent : export DEVKITPRO=/opt/devkitpro)
endif
include $(DEVKITPRO)/libnx/switch_rules
APP_TITLE := Banc processeur TLOU
APP_AUTHOR := thcolin
APP_VERSION := 2
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS := -g -Wall -O2 $(ARCH) -D__SWITCH__ -Iinclude -I. -I$(LIBNX)/include
LDFLAGS := -specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,-Map,banc.map
OBJETS := $(patsubst %.c,obj/%.o,$(wildcard *.c)) $(sort $(wildcard var/*.o))
tlou-banc.nro: tlou-banc.elf tlou-banc.nacp
	elf2nro $< $@ --icon=$(LIBNX)/default_icon.jpg --nacp=tlou-banc.nacp
tlou-banc.elf: $(OBJETS)
	$(CC) $(LDFLAGS) $^ -L$(LIBNX)/lib -lnx -lm -o $@
obj/%.o: %.c $(wildcard include/*.h) variantes.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@
