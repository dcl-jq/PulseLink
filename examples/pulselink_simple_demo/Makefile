CC ?= gcc
SDK_ROOT ?= ../..
SDK_ROOT_ABS := $(abspath $(SDK_ROOT))
SDK_INCLUDE_DIR ?= $(if $(wildcard $(SDK_ROOT_ABS)/include/pulselink/pulselink_simple.h),$(SDK_ROOT_ABS)/include,$(SDK_ROOT_ABS)/sdk/include)
SDK_LIB_DIR ?= $(if $(wildcard $(SDK_ROOT_ABS)/lib/libpulselink.dylib $(SDK_ROOT_ABS)/lib/libpulselink.so),$(SDK_ROOT_ABS)/lib,$(SDK_ROOT_ABS)/sdk/build/mac-arm64)
PLATFORM ?= mac-arm64
BUILD_DIR ?= build/$(PLATFORM)

CPPFLAGS ?= -I$(SDK_INCLUDE_DIR)
CFLAGS ?= -O2 -Wall -Wextra -Werror
LDFLAGS ?= -L$(SDK_LIB_DIR) -Wl,-rpath,$(SDK_LIB_DIR)
LDLIBS ?= -lpulselink -lpthread

SERVER_TARGET ?= $(BUILD_DIR)/pulselink_simple_server_demo
CLIENT_TARGET ?= $(BUILD_DIR)/pulselink_simple_client_demo

.PHONY: all clean

all: $(SERVER_TARGET) $(CLIENT_TARGET)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(SERVER_TARGET): pulselink_simple_server_demo.c | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $< $(LDFLAGS) $(LDLIBS)

$(CLIENT_TARGET): pulselink_simple_client_demo.c | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $< $(LDFLAGS) $(LDLIBS)

clean:
	rm -rf $(BUILD_DIR)
