# Dans l'image devkitpro/devkita64. Montages : /r (tools), /olympus, /gcn, /spirv-cross, /t (bibliotheques.sh et gnm.sh).
# make            tlou-suite.nro ; make DEBUG=1 : deko3d avec vérifications ; DEBUG=1 MESURE=1 : outils de mise au point, deko3d sans vérifications
,:=,
include $(DEVKITPRO)/libnx/switch_rules
APP_TITLE := TLOU essai 9
APP_AUTHOR := thcolin
APP_VERSION := 9
R := /r/portage/rendu
NOM := tlou-suite$(if $(DEBUG),-debug)
O := obj$(if $(DEBUG),-debug)
X := /gcn/externals
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS := -g -O2 -Wall -Wno-switch -Wno-parentheses -Wno-invalid-offsetof -ffunction-sections -fdata-sections $(ARCH) -D__SWITCH__ -DNDEBUG -DFMT_USE_NONTYPE_TEMPLATE_ARGS=0 -I$(O) -I$(R) -I/t/gnm -I/t -I/gcn/include -I/gcn/src -I/gcn -I/spirv-cross \
  -I$X/fmt/include -I$X/magic_enum/include -I$X/boost -I$X/sirit/include -I$X/sirit/externals/SPIRV-Headers/include -I$X/sirit/externals/SPIRV-Headers/include/spirv/unified1 -I/olympus/switch/include -idirafter /olympus/third_party/deko3d/source -I$(LIBNX)/include -I$(PORTLIBS)/include
CFLAGS += $(if $(DEBUG),-DTRACE)
LDFLAGS := $(if $(DEBUG),-Wl$(,)--wrap=errorApplicationCreate) $(if $(DEBUG)$(MESURE),,-Wl$(,)--wrap=_ZN2dk6detail10RaiseErrorE8DkResult) -Wl$(,)--wrap=diagAbortWithResult -specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,--gc-sections -Wl,-Map,$(NOM).map
SRC := memoire espace images shaders dessin file commun/glsl switch/sans_msl suite/principal
OBJ := $(SRC:%=$(O)/%.o) $(O)/clocks_nx.o $(O)/nus.o /t/gnm.o $(wildcard /t/gow3_uam.o)
NUS := plein.vert lisser.frag catmull.frag agrandir.frag copier.frag
$(NOM).nro: $(NOM).elf $(NOM).nacp
	elf2nro $< $@ --icon=$(LIBNX)/default_icon.jpg --nacp=$(NOM).nacp
$(NOM).elf: $(OBJ)
	$(CXX) $(LDFLAGS) $^ /t/librendu-tiers.a -L$(PORTLIBS)/lib -L$(LIBNX)/lib -ldeko3d$(if $(DEBUG),$(if $(MESURE),,d)) -lz -lnx -lm -o $@
	perl $(R)/switch/sans-gcs.pl $@
$(O)/%.dksh: $(R)/shaders/%
	@mkdir -p $(O)
	uam -s $(patsubst .%,%,$(suffix $*)) -o $@ $<
$(O)/nus.s: $(NUS:%=$(O)/%.dksh)
	bin2s -a 8 -H $(O)/shaders.h $^ > $@
$(O)/nus.o: $(O)/nus.s
	$(CC) $(ARCH) -c $< -o $@
$(O)/%.o: $(R)/%.cpp $(wildcard $(R)/*.h) $(wildcard $(R)/commun/*.h) $(O)/nus.s
	@mkdir -p $(dir $@)
	$(CXX) $(CFLAGS) -std=gnu++23 -c $< -o $@
$(O)/espace.o: CFLAGS += -fno-access-control -D__DK_INTERNAL__
$(O)/clocks_nx.o: /olympus/switch/source/clocks_nx.c
	@mkdir -p $(O)
	$(CC) $(CFLAGS) -w -c $< -o $@
