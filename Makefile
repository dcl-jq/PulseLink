CROSS_COMPILE ?=
CC := $(CROSS_COMPILE)gcc
MAC_ARM64_CC ?= cc
AR := $(CROSS_COMPILE)ar
READELF := $(CROSS_COMPILE)readelf
VERSION_FILE := VERSION
PULSELINK_VERSION := $(strip $(shell test -f $(VERSION_FILE) && cat $(VERSION_FILE)))
VERSION_PARTS := $(subst ., ,$(PULSELINK_VERSION))
PULSELINK_VERSION_MAJOR := $(word 1,$(VERSION_PARTS))
PULSELINK_VERSION_MINOR := $(word 2,$(VERSION_PARTS))
PULSELINK_VERSION_PATCH := $(word 3,$(VERSION_PARTS))

ifeq ($(PULSELINK_VERSION),)
$(error Missing VERSION file or empty version)
endif
ifneq ($(words $(VERSION_PARTS)),3)
$(error VERSION must use MAJOR.MINOR.PATCH format, got '$(PULSELINK_VERSION)')
endif
ifneq ($(shell printf '%s\n' '$(PULSELINK_VERSION)' | sed -n '/^[0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*$$/p'),$(PULSELINK_VERSION))
$(error VERSION must contain numeric MAJOR.MINOR.PATCH, got '$(PULSELINK_VERSION)')
endif

SDK_DIR := sdk
BUILD_ROOT := $(SDK_DIR)/build
PLATFORM ?= $(if $(CROSS_COMPILE),sigmastar,mac-arm64)
BUILD_DIR := $(BUILD_ROOT)/$(PLATFORM)
LIB := $(BUILD_DIR)/libpulselink.so
MAC_ARM64_DYLIB := $(BUILD_ROOT)/mac-arm64/libpulselink.dylib
MAC_ARM64_RTP_TEST := $(BUILD_ROOT)/mac-arm64/test_rtp
MAC_ARM64_API_TEST := $(BUILD_ROOT)/mac-arm64/test_api
MAC_ARM64_SIMPLE_TEST := $(BUILD_ROOT)/mac-arm64/test_simple
PL_UNITEST := examples/pulselink_unitest/build/mac-arm64/pulselink_mac_arm64_unitest
QT_SESSION_DEMO_DIR := $(BUILD_ROOT)/mac-arm64/qt_session_demo_arm
QT_SESSION_DEMO := $(QT_SESSION_DEMO_DIR)/qt_session_demo
QT_SIMPLE_DEMO_DIR := $(BUILD_ROOT)/mac-arm64/qt_simple_demo
QT_SIMPLE_DEMO := $(QT_SIMPLE_DEMO_DIR)/qt_simple_demo
EXPORT_ROOT := export/$(PULSELINK_VERSION)
SIMPLE_EXPORT_ROOT := export/$(PULSELINK_VERSION)_simple
EXPORT_DIR ?= $(EXPORT_ROOT)/$(PLATFORM)
MAC_ARM64_EXPORT_DIR ?= $(EXPORT_ROOT)/mac-arm64
SIGMASTAR_EXPORT_DIR ?= $(EXPORT_ROOT)/sigmastar
ANDROID_ARM_EXPORT_DIR ?= $(EXPORT_ROOT)/android/arm
ANDROID_AARCH64_EXPORT_DIR ?= $(EXPORT_ROOT)/android/aarch64
MAC_ARM64_SIMPLE_EXPORT_DIR ?= $(SIMPLE_EXPORT_ROOT)/mac-arm64
SIGMASTAR_SIMPLE_EXPORT_DIR ?= $(SIMPLE_EXPORT_ROOT)/sigmastar
ANDROID_ARM_SIMPLE_EXPORT_DIR ?= $(SIMPLE_EXPORT_ROOT)/android/arm
ANDROID_AARCH64_SIMPLE_EXPORT_DIR ?= $(SIMPLE_EXPORT_ROOT)/android/aarch64

SDK_INCLUDE_DIR := $(SDK_DIR)/include
SDK_SRC_DIR := $(SDK_DIR)/src
SDK_TEST_DIR := $(SDK_DIR)/tests
SDK_HEADERS := $(wildcard $(SDK_INCLUDE_DIR)/pulselink/*.h) $(wildcard $(SDK_SRC_DIR)/*.h)

SRC := $(SDK_SRC_DIR)/pl.c $(SDK_SRC_DIR)/pl_simple.c $(SDK_SRC_DIR)/pl_client.c $(SDK_SRC_DIR)/pl_session.c $(SDK_SRC_DIR)/pl_signaling.c $(SDK_SRC_DIR)/pl_protocol.c $(SDK_SRC_DIR)/pl_media_transport.c $(SDK_SRC_DIR)/pl_media_handshake.c $(SDK_SRC_DIR)/pl_media.c $(SDK_SRC_DIR)/rtp.c $(SDK_SRC_DIR)/h264.c $(SDK_SRC_DIR)/audio.c
OBJ := $(patsubst $(SDK_SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(SRC))
MAC_ARM64_OBJ := $(patsubst $(SDK_SRC_DIR)/%.c,$(BUILD_ROOT)/mac-arm64/%.o,$(SRC))

CPPFLAGS ?= -I$(SDK_INCLUDE_DIR) -I$(SDK_SRC_DIR)
CPPFLAGS += -DPULSELINK_VERSION_MAJOR=$(PULSELINK_VERSION_MAJOR)
CPPFLAGS += -DPULSELINK_VERSION_MINOR=$(PULSELINK_VERSION_MINOR)
CPPFLAGS += -DPULSELINK_VERSION_PATCH=$(PULSELINK_VERSION_PATCH)
CPPFLAGS += -DPULSELINK_VERSION=\"$(PULSELINK_VERSION)\"
CFLAGS ?= -O2 -Wall -Wextra -Werror -fPIC
LDFLAGS ?=
LDLIBS ?= -lpthread
EXPORT_DOCS := docs/pulselink_api_business_guide.html
EXPORT_SIMPLE_DOCS := docs/pulselink_simple_api_guide.html
EXPORT_DEMO := examples/pulselink_unitest/pulselink_unitest.c examples/pulselink_unitest/Makefile examples/pulselink_unitest/README.md examples/media/sample.h264
EXPORT_SIMPLE_UNITTEST := examples/pulselink_simple_unittest/pulselink_simple_unittest.c examples/pulselink_simple_unittest/Makefile examples/pulselink_simple_unittest/README.md
EXPORT_SIMPLE_DEMO := examples/pulselink_simple_demo/pulselink_simple_server_demo.c examples/pulselink_simple_demo/pulselink_simple_client_demo.c examples/pulselink_simple_demo/Makefile examples/pulselink_simple_demo/README.md
GIT_COMMIT := $(shell git rev-parse --short HEAD 2>/dev/null || printf unknown)
BUILD_TIMESTAMP_UTC := $(shell date -u +%Y-%m-%dT%H:%M:%SZ)
ifeq ($(PLATFORM),mac-arm64)
EXPORT_LIB := $(MAC_ARM64_DYLIB)
EXPORT_LIB_TARGET := mac-arm64-lib
else
EXPORT_LIB := $(LIB)
EXPORT_LIB_TARGET := $(LIB)
endif

.PHONY: all clean inspect test mac-arm64-test mac-arm64-lib qt-session-demo qt-simple-demo examples export export-doc export-simple-doc export-mac-arm64 export-sigmastar export-android-arm export-android-aarch64 export-simple-mac-arm64 export-simple-sigmastar export-simple-android-arm export-simple-android-aarch64 export-all export-simple-release

ifeq ($(PLATFORM),mac-arm64)
all: mac-arm64-lib
else
all: $(LIB)
endif

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_ROOT)/mac-arm64/%.o: $(SDK_SRC_DIR)/%.c $(SDK_HEADERS)
	mkdir -p $(dir $@)
	$(MAC_ARM64_CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: $(SDK_SRC_DIR)/%.c $(SDK_HEADERS) | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(LIB): $(OBJ)
	$(CC) -shared -Wl,-soname,libpulselink.so -o $@ $^ $(LDFLAGS) $(LDLIBS)

$(MAC_ARM64_DYLIB): $(MAC_ARM64_OBJ)
	$(MAC_ARM64_CC) -dynamiclib -install_name @rpath/libpulselink.dylib -o $@ $^ $(LDFLAGS) $(LDLIBS)

mac-arm64-lib: $(MAC_ARM64_DYLIB)

$(MAC_ARM64_RTP_TEST): $(SDK_TEST_DIR)/test_rtp.c $(SDK_SRC_DIR)/rtp.c $(SDK_SRC_DIR)/h264.c $(SDK_SRC_DIR)/audio.c $(SDK_HEADERS)
	mkdir -p $(dir $@)
	$(MAC_ARM64_CC) $(CPPFLAGS) $(CFLAGS) $(filter %.c,$^) -o $@

$(MAC_ARM64_API_TEST): $(SDK_TEST_DIR)/test_api.c $(SRC) $(SDK_HEADERS)
	mkdir -p $(dir $@)
	$(MAC_ARM64_CC) $(CPPFLAGS) $(CFLAGS) $(filter %.c,$^) -o $@ $(LDLIBS)

$(MAC_ARM64_SIMPLE_TEST): $(SDK_TEST_DIR)/test_simple.c $(SRC) $(SDK_HEADERS)
	mkdir -p $(dir $@)
	$(MAC_ARM64_CC) $(CPPFLAGS) $(CFLAGS) $(filter %.c,$^) -o $@ $(LDLIBS)

mac-arm64-test: $(MAC_ARM64_RTP_TEST) $(MAC_ARM64_API_TEST) $(MAC_ARM64_SIMPLE_TEST)
	$(MAC_ARM64_RTP_TEST)
	$(MAC_ARM64_API_TEST)
	$(MAC_ARM64_SIMPLE_TEST)

test: mac-arm64-test

$(QT_SESSION_DEMO): examples/qt_session_demo/main.cpp examples/qt_session_demo/CMakeLists.txt $(MAC_ARM64_DYLIB)
	env PKG_CONFIG_PATH=/opt/homebrew/lib/pkgconfig:/opt/homebrew/opt/ffmpeg/lib/pkgconfig cmake -S examples/qt_session_demo -B $(QT_SESSION_DEMO_DIR) -DCMAKE_PREFIX_PATH=/opt/homebrew/opt/qt -DPKG_CONFIG_EXECUTABLE=/opt/homebrew/bin/pkg-config -DPULSELINK_LIB_DIR=$$PWD/$(BUILD_ROOT)/mac-arm64
	cmake --build $(QT_SESSION_DEMO_DIR)

qt-session-demo: $(QT_SESSION_DEMO)

$(QT_SIMPLE_DEMO): examples/qt_simple_demo/main.cpp examples/qt_simple_demo/CMakeLists.txt $(MAC_ARM64_DYLIB)
	env PKG_CONFIG_PATH=/opt/homebrew/lib/pkgconfig:/opt/homebrew/opt/ffmpeg/lib/pkgconfig cmake -S examples/qt_simple_demo -B $(QT_SIMPLE_DEMO_DIR) -DCMAKE_PREFIX_PATH=/opt/homebrew/opt/qt -DPKG_CONFIG_EXECUTABLE=/opt/homebrew/bin/pkg-config -DPULSELINK_LIB_DIR=$$PWD/$(BUILD_ROOT)/mac-arm64
	cmake --build $(QT_SIMPLE_DEMO_DIR)

qt-simple-demo: $(QT_SIMPLE_DEMO)

$(PL_UNITEST): $(MAC_ARM64_DYLIB)
	$(MAKE) -C examples/pulselink_unitest PLATFORM=mac-arm64 SDK_ROOT=../..

examples: $(PL_UNITEST)

define write_manifest
	@printf "sdk_version=%s\n" "$(PULSELINK_VERSION)" > "$(1)/manifest.txt"
	@printf "git_commit=%s\n" "$(GIT_COMMIT)" >> "$(1)/manifest.txt"
	@printf "build_platform=%s\n" "$(2)" >> "$(1)/manifest.txt"
	@printf "build_timestamp_utc=%s\n" "$(BUILD_TIMESTAMP_UTC)" >> "$(1)/manifest.txt"
endef

export: $(EXPORT_LIB_TARGET)
	test -n "$(EXPORT_DIR)"
	rm -rf "$(EXPORT_DIR)"
	mkdir -p $(EXPORT_DIR)/include $(EXPORT_DIR)/lib $(EXPORT_DIR)/examples/pulselink_unitest
	cp -R $(SDK_INCLUDE_DIR)/pulselink $(EXPORT_DIR)/include/
	cp $(EXPORT_LIB) $(EXPORT_DIR)/lib/
	cp $(EXPORT_DEMO) $(EXPORT_DIR)/examples/pulselink_unitest/
	cp $(VERSION_FILE) $(EXPORT_DIR)/
	$(call write_manifest,$(EXPORT_DIR),$(PLATFORM))
	@printf "Exported PulseLink SDK package to %s\n" "$(EXPORT_DIR)"

export-doc:
	mkdir -p $(EXPORT_ROOT)/doc
	cp $(EXPORT_DOCS) $(EXPORT_ROOT)/doc/
	@printf "Exported PulseLink SDK docs to %s\n" "$(EXPORT_ROOT)/doc"

export-simple-doc:
	mkdir -p $(SIMPLE_EXPORT_ROOT)/doc
	cp $(EXPORT_SIMPLE_DOCS) $(SIMPLE_EXPORT_ROOT)/doc/
	cp -R docs/assets $(SIMPLE_EXPORT_ROOT)/doc/
	@printf "Exported PulseLink Simple API docs to %s\n" "$(SIMPLE_EXPORT_ROOT)/doc"

export-mac-arm64: mac-arm64-lib
	test -n "$(MAC_ARM64_EXPORT_DIR)"
	rm -rf "$(MAC_ARM64_EXPORT_DIR)"
	mkdir -p $(MAC_ARM64_EXPORT_DIR)/include $(MAC_ARM64_EXPORT_DIR)/lib $(MAC_ARM64_EXPORT_DIR)/examples/pulselink_unitest
	cp -R $(SDK_INCLUDE_DIR)/pulselink $(MAC_ARM64_EXPORT_DIR)/include/
	cp $(MAC_ARM64_DYLIB) $(MAC_ARM64_EXPORT_DIR)/lib/
	cp $(EXPORT_DEMO) $(MAC_ARM64_EXPORT_DIR)/examples/pulselink_unitest/
	cp $(VERSION_FILE) $(MAC_ARM64_EXPORT_DIR)/
	$(call write_manifest,$(MAC_ARM64_EXPORT_DIR),mac-arm64)
	@printf "Exported PulseLink SDK package to %s\n" "$(MAC_ARM64_EXPORT_DIR)"

export-sigmastar:
	test -f $(BUILD_ROOT)/sigmastar/libpulselink.so
	test -n "$(SIGMASTAR_EXPORT_DIR)"
	rm -rf "$(SIGMASTAR_EXPORT_DIR)"
	mkdir -p $(SIGMASTAR_EXPORT_DIR)/include $(SIGMASTAR_EXPORT_DIR)/lib $(SIGMASTAR_EXPORT_DIR)/examples/pulselink_unitest
	cp -R $(SDK_INCLUDE_DIR)/pulselink $(SIGMASTAR_EXPORT_DIR)/include/
	cp $(BUILD_ROOT)/sigmastar/libpulselink.so $(SIGMASTAR_EXPORT_DIR)/lib/
	cp $(EXPORT_DEMO) $(SIGMASTAR_EXPORT_DIR)/examples/pulselink_unitest/
	cp $(VERSION_FILE) $(SIGMASTAR_EXPORT_DIR)/
	$(call write_manifest,$(SIGMASTAR_EXPORT_DIR),sigmastar)
	@printf "Exported PulseLink SDK package to %s\n" "$(SIGMASTAR_EXPORT_DIR)"

export-android-arm:
	test -f $(BUILD_ROOT)/android/arm/libpulselink.so
	test -n "$(ANDROID_ARM_EXPORT_DIR)"
	rm -rf "$(ANDROID_ARM_EXPORT_DIR)"
	mkdir -p $(ANDROID_ARM_EXPORT_DIR)/include $(ANDROID_ARM_EXPORT_DIR)/lib $(ANDROID_ARM_EXPORT_DIR)/examples/pulselink_unitest
	cp -R $(SDK_INCLUDE_DIR)/pulselink $(ANDROID_ARM_EXPORT_DIR)/include/
	cp $(BUILD_ROOT)/android/arm/libpulselink.so $(ANDROID_ARM_EXPORT_DIR)/lib/
	cp $(EXPORT_DEMO) $(ANDROID_ARM_EXPORT_DIR)/examples/pulselink_unitest/
	cp $(VERSION_FILE) $(ANDROID_ARM_EXPORT_DIR)/
	$(call write_manifest,$(ANDROID_ARM_EXPORT_DIR),android-arm)
	@printf "Exported PulseLink SDK package to %s\n" "$(ANDROID_ARM_EXPORT_DIR)"

export-android-aarch64:
	test -f $(BUILD_ROOT)/android/aarch64/libpulselink.so
	test -n "$(ANDROID_AARCH64_EXPORT_DIR)"
	rm -rf "$(ANDROID_AARCH64_EXPORT_DIR)"
	mkdir -p $(ANDROID_AARCH64_EXPORT_DIR)/include $(ANDROID_AARCH64_EXPORT_DIR)/lib $(ANDROID_AARCH64_EXPORT_DIR)/examples/pulselink_unitest
	cp -R $(SDK_INCLUDE_DIR)/pulselink $(ANDROID_AARCH64_EXPORT_DIR)/include/
	cp $(BUILD_ROOT)/android/aarch64/libpulselink.so $(ANDROID_AARCH64_EXPORT_DIR)/lib/
	cp $(EXPORT_DEMO) $(ANDROID_AARCH64_EXPORT_DIR)/examples/pulselink_unitest/
	cp $(VERSION_FILE) $(ANDROID_AARCH64_EXPORT_DIR)/
	$(call write_manifest,$(ANDROID_AARCH64_EXPORT_DIR),android-aarch64)
	@printf "Exported PulseLink SDK package to %s\n" "$(ANDROID_AARCH64_EXPORT_DIR)"

export-simple-mac-arm64: mac-arm64-lib
	test -n "$(MAC_ARM64_SIMPLE_EXPORT_DIR)"
	rm -rf "$(MAC_ARM64_SIMPLE_EXPORT_DIR)"
	mkdir -p $(MAC_ARM64_SIMPLE_EXPORT_DIR)/include/pulselink $(MAC_ARM64_SIMPLE_EXPORT_DIR)/lib $(MAC_ARM64_SIMPLE_EXPORT_DIR)/examples/pulselink_simple_unittest $(MAC_ARM64_SIMPLE_EXPORT_DIR)/examples/pulselink_simple_demo
	cp $(SDK_INCLUDE_DIR)/pulselink/pulselink_simple.h $(MAC_ARM64_SIMPLE_EXPORT_DIR)/include/pulselink/
	cp $(MAC_ARM64_DYLIB) $(MAC_ARM64_SIMPLE_EXPORT_DIR)/lib/
	cp $(EXPORT_SIMPLE_UNITTEST) $(MAC_ARM64_SIMPLE_EXPORT_DIR)/examples/pulselink_simple_unittest/
	cp $(EXPORT_SIMPLE_DEMO) $(MAC_ARM64_SIMPLE_EXPORT_DIR)/examples/pulselink_simple_demo/
	cp $(VERSION_FILE) $(MAC_ARM64_SIMPLE_EXPORT_DIR)/
	$(call write_manifest,$(MAC_ARM64_SIMPLE_EXPORT_DIR),mac-arm64-simple)
	@printf "Exported PulseLink Simple API package to %s\n" "$(MAC_ARM64_SIMPLE_EXPORT_DIR)"

export-simple-sigmastar:
	test -f $(BUILD_ROOT)/sigmastar/libpulselink.so
	test -n "$(SIGMASTAR_SIMPLE_EXPORT_DIR)"
	rm -rf "$(SIGMASTAR_SIMPLE_EXPORT_DIR)"
	mkdir -p $(SIGMASTAR_SIMPLE_EXPORT_DIR)/include/pulselink $(SIGMASTAR_SIMPLE_EXPORT_DIR)/lib $(SIGMASTAR_SIMPLE_EXPORT_DIR)/examples/pulselink_simple_unittest $(SIGMASTAR_SIMPLE_EXPORT_DIR)/examples/pulselink_simple_demo
	cp $(SDK_INCLUDE_DIR)/pulselink/pulselink_simple.h $(SIGMASTAR_SIMPLE_EXPORT_DIR)/include/pulselink/
	cp $(BUILD_ROOT)/sigmastar/libpulselink.so $(SIGMASTAR_SIMPLE_EXPORT_DIR)/lib/
	cp $(EXPORT_SIMPLE_UNITTEST) $(SIGMASTAR_SIMPLE_EXPORT_DIR)/examples/pulselink_simple_unittest/
	cp $(EXPORT_SIMPLE_DEMO) $(SIGMASTAR_SIMPLE_EXPORT_DIR)/examples/pulselink_simple_demo/
	cp $(VERSION_FILE) $(SIGMASTAR_SIMPLE_EXPORT_DIR)/
	$(call write_manifest,$(SIGMASTAR_SIMPLE_EXPORT_DIR),sigmastar-simple)
	@printf "Exported PulseLink Simple API package to %s\n" "$(SIGMASTAR_SIMPLE_EXPORT_DIR)"

export-simple-android-arm:
	test -f $(BUILD_ROOT)/android/arm/libpulselink.so
	test -n "$(ANDROID_ARM_SIMPLE_EXPORT_DIR)"
	rm -rf "$(ANDROID_ARM_SIMPLE_EXPORT_DIR)"
	mkdir -p $(ANDROID_ARM_SIMPLE_EXPORT_DIR)/include/pulselink $(ANDROID_ARM_SIMPLE_EXPORT_DIR)/lib $(ANDROID_ARM_SIMPLE_EXPORT_DIR)/examples/pulselink_simple_unittest $(ANDROID_ARM_SIMPLE_EXPORT_DIR)/examples/pulselink_simple_demo
	cp $(SDK_INCLUDE_DIR)/pulselink/pulselink_simple.h $(ANDROID_ARM_SIMPLE_EXPORT_DIR)/include/pulselink/
	cp $(BUILD_ROOT)/android/arm/libpulselink.so $(ANDROID_ARM_SIMPLE_EXPORT_DIR)/lib/
	cp $(EXPORT_SIMPLE_UNITTEST) $(ANDROID_ARM_SIMPLE_EXPORT_DIR)/examples/pulselink_simple_unittest/
	cp $(EXPORT_SIMPLE_DEMO) $(ANDROID_ARM_SIMPLE_EXPORT_DIR)/examples/pulselink_simple_demo/
	cp $(VERSION_FILE) $(ANDROID_ARM_SIMPLE_EXPORT_DIR)/
	$(call write_manifest,$(ANDROID_ARM_SIMPLE_EXPORT_DIR),android-arm-simple)
	@printf "Exported PulseLink Simple API package to %s\n" "$(ANDROID_ARM_SIMPLE_EXPORT_DIR)"

export-simple-android-aarch64:
	test -f $(BUILD_ROOT)/android/aarch64/libpulselink.so
	test -n "$(ANDROID_AARCH64_SIMPLE_EXPORT_DIR)"
	rm -rf "$(ANDROID_AARCH64_SIMPLE_EXPORT_DIR)"
	mkdir -p $(ANDROID_AARCH64_SIMPLE_EXPORT_DIR)/include/pulselink $(ANDROID_AARCH64_SIMPLE_EXPORT_DIR)/lib $(ANDROID_AARCH64_SIMPLE_EXPORT_DIR)/examples/pulselink_simple_unittest $(ANDROID_AARCH64_SIMPLE_EXPORT_DIR)/examples/pulselink_simple_demo
	cp $(SDK_INCLUDE_DIR)/pulselink/pulselink_simple.h $(ANDROID_AARCH64_SIMPLE_EXPORT_DIR)/include/pulselink/
	cp $(BUILD_ROOT)/android/aarch64/libpulselink.so $(ANDROID_AARCH64_SIMPLE_EXPORT_DIR)/lib/
	cp $(EXPORT_SIMPLE_UNITTEST) $(ANDROID_AARCH64_SIMPLE_EXPORT_DIR)/examples/pulselink_simple_unittest/
	cp $(EXPORT_SIMPLE_DEMO) $(ANDROID_AARCH64_SIMPLE_EXPORT_DIR)/examples/pulselink_simple_demo/
	cp $(VERSION_FILE) $(ANDROID_AARCH64_SIMPLE_EXPORT_DIR)/
	$(call write_manifest,$(ANDROID_AARCH64_SIMPLE_EXPORT_DIR),android-aarch64-simple)
	@printf "Exported PulseLink Simple API package to %s\n" "$(ANDROID_AARCH64_SIMPLE_EXPORT_DIR)"

export-all: export-doc export-mac-arm64 export-sigmastar export-android-arm export-android-aarch64

export-simple-release: export-simple-doc export-simple-mac-arm64 export-simple-sigmastar export-simple-android-arm export-simple-android-aarch64

ifeq ($(PLATFORM),mac-arm64)
inspect: $(MAC_ARM64_DYLIB)
	file $(MAC_ARM64_DYLIB)
else
inspect: $(LIB)
	file $(LIB)
	$(READELF) -h $(LIB)
endif

clean:
	rm -rf $(BUILD_ROOT)
