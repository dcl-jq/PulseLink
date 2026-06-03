CC ?= gcc
SDK_ROOT ?= ../..
SDK_ROOT_ABS := $(abspath $(SDK_ROOT))
SDK_INCLUDE_DIR ?= $(if $(wildcard $(SDK_ROOT_ABS)/include/pulselink/pulselink_simple.h),$(SDK_ROOT_ABS)/include,$(SDK_ROOT_ABS)/sdk/include)
SDK_LIB_DIR ?= $(if $(wildcard $(SDK_ROOT_ABS)/lib/libpulselink.dylib $(SDK_ROOT_ABS)/lib/libpulselink.so),$(SDK_ROOT_ABS)/lib,$(SDK_ROOT_ABS)/sdk/build/mac-arm64)
PLATFORM ?= mac-arm64
BUILD_DIR ?= build/$(PLATFORM)
PLATFORM_NAME := $(subst -,_,$(subst /,_,$(PLATFORM)))
TARGET_NAME ?= pulselink_simple_$(PLATFORM_NAME)_unittest
TARGET ?= $(BUILD_DIR)/$(TARGET_NAME)

CPPFLAGS ?= -I$(SDK_INCLUDE_DIR)
CFLAGS ?= -O2 -Wall -Wextra -Werror
LDFLAGS ?= -L$(SDK_LIB_DIR) -Wl,-rpath,$(SDK_LIB_DIR)
LDLIBS ?= -lpulselink -lpthread

.PHONY: all clean run

all: $(TARGET)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(TARGET): pulselink_simple_unittest.c | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $< $(LDFLAGS) $(LDLIBS)

run: $(TARGET)
	$(TARGET)

clean:
	rm -rf $(BUILD_DIR)
