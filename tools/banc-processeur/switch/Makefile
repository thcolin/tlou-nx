# Mêmes options que switch/Makefile d'OlympusPort pour le code traduit, avec x28 réservé à la base mémoire.
ifeq ($(strip $(DEVKITPRO)),)
$(error DEVKITPRO absent : export DEVKITPRO=/opt/devkitpro)
endif
include $(DEVKITPRO)/libnx/switch_rules
APP_TITLE := Banc processeur TLOU
APP_AUTHOR := thcolin
APP_VERSION := 1
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS := -g -Wall -O2 -ffunction-sections $(ARCH) -D__SWITCH__ -ffp-contract=off -fno-strict-aliasing \
	-ffixed-x28 -DBANC_REGISTRE -Iinclude -Ijeu -I$(LIBNX)/include
LDFLAGS := -specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,-Map,banc.map
OBJETS := $(patsubst %.c,obj/%.o,$(wildcard *.c jeu/*.c))
tlou-banc.nro: tlou-banc.elf tlou-banc.nacp
	elf2nro $< $@ --icon=$(LIBNX)/default_icon.jpg --nacp=tlou-banc.nacp
tlou-banc.elf: $(OBJETS)
	$(CC) $(LDFLAGS) $^ -L$(LIBNX)/lib -lnx -lm -o $@
obj/%.o: %.c
	@mkdir -p $(dir $@)
	@echo $<
	@$(CC) $(CFLAGS) $(if $(filter jeu/%,$<),-w) -c $< -o $@
