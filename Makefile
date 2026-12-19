ifeq ($(strip $(DEVKITPRO)),)
$(error DEVKITPRO is not set. Start the devkitPro MSYS2 terminal)
endif
TOPDIR ?= $(CURDIR)
include $(DEVKITPRO)/libnx/switch_rules
TARGET := ChroNova
BUILD := build
SOURCES := source
APP_TITLE := ChroNova
APP_AUTHOR := ChroNova-NX
APP_VERSION := 0.3.0
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
PKG := $(DEVKITPRO)/portlibs/switch/bin/aarch64-none-elf-pkg-config
# Use the portlibs' pkg-config data, not the host libraries.
PACKAGES := sdl2 SDL2_ttf libcurl libxml-2.0 minizip libpng libjpeg
CFLAGS = -g -O2 -Wall -ffunction-sections -fdata-sections $(ARCH) -D__SWITCH__ $(INCLUDE) $(shell $(PKG) --cflags $(PACKAGES))
CXXFLAGS = $(CFLAGS) -std=gnu++17 -fexceptions
LDFLAGS = -specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)
LIBS = $(shell $(PKG) --static --libs $(PACKAGES)) -lnx
LIBDIRS := $(PORTLIBS) $(LIBNX)
ifneq ($(BUILD),$(notdir $(CURDIR)))
export OUTPUT := $(CURDIR)/$(TARGET)
export TOPDIR := $(CURDIR)
export VPATH := $(CURDIR)/source
export DEPSDIR := $(CURDIR)/$(BUILD)
export OFILES := $(patsubst %.cpp,%.o,$(notdir $(wildcard source/*.cpp)))
export INCLUDE := $(foreach dir,$(LIBDIRS),-I$(dir)/include)
export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)
export LD := $(CXX)
export APP_ICON := $(TOPDIR)/icon.jpg
export NROFLAGS := --icon=$(APP_ICON) --nacp=$(OUTPUT).nacp
.PHONY: all $(BUILD) clean
all: $(BUILD)
$(BUILD):
	@mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile
clean:
	rm -rf $(BUILD) $(TARGET).nro $(TARGET).elf $(TARGET).nacp
else
.PHONY: all
all: $(OUTPUT).nro
$(OUTPUT).nro: $(OUTPUT).elf $(OUTPUT).nacp
$(OUTPUT).elf: $(OFILES)
-include $(OFILES:.o=.d)
endif
