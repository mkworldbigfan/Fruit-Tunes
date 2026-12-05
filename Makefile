
.SUFFIXES:


ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

include $(DEVKITARM)/3ds_rules

TARGET          := frtn
BUILD           := build
SOURCES         := source third_party/faad2/libfaad
DATA            := data
INCLUDES        := include third_party/faad2/include third_party/faad2/libfaad
GRAPHICS        := gfx
GFXBUILD        := $(BUILD)
ROMFS           := romfs

APP_TITLE       := Fruit-Tunes!
APP_DESCRIPTION := FRTN
APP_AUTHOR      := harina
ICON            := meta/icon.png

ARCH    := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

CFLAGS  := -g -Wall -O2 -mword-relocations \
           -ffunction-sections \
           $(ARCH)

CFLAGS  += $(INCLUDE) -D__3DS__ -I$(PORTLIBS)/include/opus -DHAVE_STDINT_H -DHAVE_INTTYPES_H -DHAVE_MEMCPY -DHAVE_STRING_H -DPACKAGE_VERSION=\"2.11.4\" -Wno-unused-but-set-variable -Wno-unused-variable

CXXFLAGS := $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++11

ASFLAGS := -g $(ARCH)
LDFLAGS  = -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

LIBS    := -lcitro2d -lcitro3d -lctru -lopusfile -lopus -lvorbisidec -logg -lm

LIBDIRS := $(PORTLIBS) $(CTRULIB)


ifneq ($(IN_BUILD),1)


export OUTPUT   := $(TARGET)
export APP_ICON := ../$(ICON)

export VPATH    := $(foreach dir,$(SOURCES),../$(dir)) \
                   $(foreach dir,$(GRAPHICS),../$(dir)) \
                   $(foreach dir,$(DATA),../$(dir))

export DEPSDIR  := .

CFILES          := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES        := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES          := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))

ifeq ($(strip $(CPPFILES)),)
    export LD   := $(CC)
else
    export LD   := $(CXX)
endif

export OFILES_SOURCES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)
export OFILES := $(OFILES_SOURCES)

export INCLUDE  := $(foreach dir,$(INCLUDES),-I../$(dir)) \
                   $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                   -I.

export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

export _3DSXDEPS := $(if $(NO_SMDH),,$(OUTPUT).smdh)

ifeq ($(strip $(NO_SMDH)),)
    export _3DSXFLAGS += --smdh=$(TARGET).smdh
endif

ifneq ($(ROMFS),)
    export _3DSXFLAGS += --romfs=../$(ROMFS)
endif

.PHONY: all clean cia

all: $(BUILD)
	@$(MAKE) --no-print-directory IN_BUILD=1 -C $(BUILD) -f ../Makefile
	@cp -f "$(BUILD)/$(TARGET).3dsx" "$(TARGET).3dsx"
	@rm -f "$(TARGET).elf" "$(TARGET).smdh"
	
cia:
	@test -f "$(ICON)" || { echo "ERR: missing $(ICON) (48x48 PNG)"; exit 1; }
	@test -f "meta/sound.wav" || { echo "ERR: missing meta/sound.wav (16-bit PCM WAV, max 3s)"; exit 1; }
	@test -f "meta/app.rsf" || { echo "ERR: missing meta/app.rsf"; exit 1; }
	@rm -f "$(BUILD)/$(TARGET).smdh" "$(BUILD)/banner.bin"
	@$(MAKE) --no-print-directory all
	@if [ -f "meta/banner.cgfx" ]; then \
		bannertool makebanner -ci "meta/banner.cgfx" -a "meta/sound.wav" -o "$(BUILD)/banner.bin"; \
	else \
		bannertool makebanner -i "meta/logo.png" -a "meta/sound.wav" -o "$(BUILD)/banner.bin"; \
	fi
	@test -f "$(BUILD)/banner.bin" || { echo "ERR: bannertool failed to generate banner.bin"; exit 1; }
	@makerom -f cia -o "$(TARGET).cia" -elf "$(BUILD)/$(TARGET).elf" -rsf "meta/app.rsf" -icon "$(BUILD)/$(TARGET).smdh" -banner "$(BUILD)/banner.bin"
	@echo maked ,,, $(TARGET).cia

$(BUILD):
	@mkdir -p $@

clean:
	@echo cleaning build shit...
	@rm -rf "$(BUILD)" "$(TARGET).3dsx" "$(TARGET).cia" "$(TARGET).smdh" "$(TARGET).elf"

else

$(OUTPUT).3dsx  : $(OUTPUT).elf $(_3DSXDEPS)
$(OFILES_SOURCES) : $(HFILES)
$(OUTPUT).elf   : $(OFILES)

-include $(DEPSDIR)/*.d

endif
