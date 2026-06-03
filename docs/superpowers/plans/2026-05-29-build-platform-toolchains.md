# Build Platform Toolchains Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace ambiguous `host` builds with explicit `mac-arm64` builds and move Android builds from Docker-managed clang to local Android NDK `28.1.13356709`.

**Architecture:** Keep `scripts/build-all` as the main orchestration entry point. Add a focused `scripts/android-ndk` wrapper that validates the local NDK and invokes `make` with NDK clang wrappers. Update Makefile paths and export/documentation to use `mac-arm64`.

**Tech Stack:** Bash, Make, macOS clang/gcc, Android NDK clang wrappers, Docker for SigmaStar only.

---

## File Structure

- Modify `Makefile`: rename host build variables/targets/exports to `mac-arm64`, keep test target behavior local to macOS arm64.
- Modify `examples/pulselink_unitest/Makefile`: default SDK lib path and platform become `mac-arm64`.
- Create `scripts/android-ndk`: validate NDK version and run local Android cross-builds.
- Modify `scripts/build-all`: remove `host`, add `mac-arm64`, route Android builds through `scripts/android-ndk`, update inspect/export paths.
- Modify `scripts/build-export`: replace the local development export command with `mac-arm64`.
- Modify `README.md`: document `mac-arm64`, Android NDK setup, SigmaStar buildtools setup, and obsolete Android buildtools.
- Modify `.gitignore`: remove the obsolete Android clang ignore line if `buildtools/` remains ignored.
- Delete the obsolete Android Docker wrapper after `scripts/android-ndk` is wired in.

### Task 1: Add Local Android NDK Wrapper

**Files:**
- Create: `scripts/android-ndk`
- Delete in Task 4 after `scripts/build-all` calls `scripts/android-ndk`: the obsolete Android Docker wrapper.

- [x] **Step 1: Write `scripts/android-ndk`**

Create executable script content:

```bash
#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
ANDROID_NDK_VERSION_REQUIRED="${ANDROID_NDK_VERSION_REQUIRED:-28.1.13356709}"
ANDROID_NDK_DIR="${ANDROID_NDK_DIR:-/Users/duchengli/Library/Android/sdk/ndk/${ANDROID_NDK_VERSION_REQUIRED}}"
ANDROID_API="${ANDROID_API:-21}"

usage() {
  cat <<'USAGE'
Usage:
  scripts/android-ndk arm [make_args...]
  scripts/android-ndk aarch64 [make_args...]
  scripts/android-ndk all [make_args...]

Environment:
  ANDROID_NDK_DIR              Path to Android NDK directory.
  ANDROID_NDK_VERSION_REQUIRED Required NDK version, default 28.1.13356709.
  ANDROID_API                  Android API level, default 21.
USAGE
}

ndk_host_tag() {
  case "$(uname -s):$(uname -m)" in
    Darwin:arm64|Darwin:x86_64)
      printf 'darwin-x86_64'
      ;;
    Linux:x86_64)
      printf 'linux-x86_64'
      ;;
    *)
      echo "Unsupported host for Android NDK: $(uname -s) $(uname -m)" >&2
      exit 1
      ;;
  esac
}

require_ndk() {
  local source_properties="${ANDROID_NDK_DIR}/source.properties"
  if [[ ! -f "${source_properties}" ]]; then
    echo "Missing Android NDK source.properties at: ${source_properties}" >&2
    echo "Install Android NDK ${ANDROID_NDK_VERSION_REQUIRED} or set ANDROID_NDK_DIR." >&2
    exit 1
  fi

  local actual_version
  actual_version="$(awk -F '= *' '/^Pkg.Revision/ {print $2}' "${source_properties}")"
  if [[ "${actual_version}" != "${ANDROID_NDK_VERSION_REQUIRED}" ]]; then
    echo "Android NDK version mismatch: expected ${ANDROID_NDK_VERSION_REQUIRED}, got ${actual_version}" >&2
    echo "Set ANDROID_NDK_DIR to Android NDK ${ANDROID_NDK_VERSION_REQUIRED}." >&2
    exit 1
  fi
}

make_android() {
  local arch="$1"
  shift
  local host_tag
  host_tag="$(ndk_host_tag)"
  local toolchain_bin="${ANDROID_NDK_DIR}/toolchains/llvm/prebuilt/${host_tag}/bin"
  local cc
  local readelf="${toolchain_bin}/llvm-readelf"
  local platform

  case "${arch}" in
    arm)
      cc="${toolchain_bin}/armv7a-linux-androideabi${ANDROID_API}-clang"
      platform="android/arm"
      ;;
    aarch64)
      cc="${toolchain_bin}/aarch64-linux-android${ANDROID_API}-clang"
      platform="android/aarch64"
      ;;
    *)
      echo "Unknown Android arch: ${arch}" >&2
      exit 2
      ;;
  esac

  if [[ ! -x "${cc}" ]]; then
    echo "Missing Android compiler: ${cc}" >&2
    exit 1
  fi
  if [[ ! -x "${readelf}" ]]; then
    echo "Missing Android llvm-readelf: ${readelf}" >&2
    exit 1
  fi

  make -C "${ROOT_DIR}" PLATFORM="${platform}" CC="${cc}" READELF="${readelf}" LDLIBS= "$@"
}

cmd="${1:-}"
case "${cmd}" in
  arm)
    require_ndk
    shift
    make_android arm "$@"
    ;;
  aarch64)
    require_ndk
    shift
    make_android aarch64 "$@"
    ;;
  all)
    require_ndk
    shift
    make_android arm "$@"
    make_android aarch64 "$@"
    ;;
  -h|--help|help|"")
    usage
    ;;
  *)
    echo "Unknown command: ${cmd}" >&2
    usage >&2
    exit 2
    ;;
esac
```

- [x] **Step 2: Mark script executable**

Run:

```bash
chmod +x scripts/android-ndk
```

Expected: `scripts/android-ndk` has executable mode.

- [x] **Step 3: Validate help output**

Run:

```bash
scripts/android-ndk --help
```

Expected: usage text mentions `ANDROID_NDK_DIR` and required version `28.1.13356709`.

### Task 2: Rename macOS Build Target To mac-arm64

**Files:**
- Modify: `Makefile`
- Modify: `examples/pulselink_unitest/Makefile`

- [x] **Step 1: Update top-level Makefile platform variables**

Replace host-specific variables with mac-arm64 names:

```make
PLATFORM ?= $(if $(CROSS_COMPILE),sigmastar,mac-arm64)
BUILD_DIR := $(BUILD_ROOT)/$(PLATFORM)
LIB := $(BUILD_DIR)/libpulselink.so
MAC_ARM64_DYLIB := $(BUILD_ROOT)/mac-arm64/libpulselink.dylib
MAC_ARM64_RTP_TEST := $(BUILD_ROOT)/mac-arm64/test_rtp
MAC_ARM64_API_TEST := $(BUILD_ROOT)/mac-arm64/test_api
PL_UNITEST := examples/pulselink_unitest/build/mac-arm64/pulselink_mac_arm64_unitest
QT_SESSION_DEMO_DIR := $(BUILD_ROOT)/mac-arm64/qt_session_demo_arm
QT_SESSION_DEMO := $(QT_SESSION_DEMO_DIR)/qt_session_demo
MAC_ARM64_EXPORT_DIR ?= export/mac-arm64
```

- [x] **Step 2: Update Makefile target names**

Use these target names and dependencies:

```make
.PHONY: all clean inspect test mac-arm64-test mac-arm64-lib qt-session-demo examples export export-doc export-mac-arm64 export-sigmastar export-android-arm export-android-aarch64 export-all

$(MAC_ARM64_DYLIB): $(patsubst $(SDK_SRC_DIR)/%.c,$(BUILD_ROOT)/mac-arm64/%.o,$(SRC))
	$(CC) -dynamiclib -install_name @rpath/libpulselink.dylib -o $@ $^ $(LDFLAGS) $(LDLIBS)

mac-arm64-lib: $(MAC_ARM64_DYLIB)

$(MAC_ARM64_RTP_TEST): $(SDK_TEST_DIR)/test_rtp.c $(SDK_SRC_DIR)/rtp.c $(SDK_SRC_DIR)/h264.c $(SDK_SRC_DIR)/audio.c
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $^ -o $@

$(MAC_ARM64_API_TEST): $(SDK_TEST_DIR)/test_api.c
	mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $^ -o $@

mac-arm64-test: $(MAC_ARM64_RTP_TEST) $(MAC_ARM64_API_TEST)
	$(MAC_ARM64_RTP_TEST)
	$(MAC_ARM64_API_TEST)

test: mac-arm64-test
```

- [x] **Step 3: Update Makefile export condition**

Use `mac-arm64` instead of `host`:

```make
ifeq ($(PLATFORM),mac-arm64)
EXPORT_LIB := $(MAC_ARM64_DYLIB)
EXPORT_LIB_TARGET := mac-arm64-lib
else
EXPORT_LIB := $(LIB)
EXPORT_LIB_TARGET := $(LIB)
endif
```

- [x] **Step 4: Update qt and examples paths**

Use mac-arm64 paths:

```make
$(QT_SESSION_DEMO): examples/qt_session_demo/main.cpp examples/qt_session_demo/CMakeLists.txt $(MAC_ARM64_DYLIB)
	env PKG_CONFIG_PATH=/opt/homebrew/lib/pkgconfig:/opt/homebrew/opt/ffmpeg/lib/pkgconfig cmake -S examples/qt_session_demo -B $(QT_SESSION_DEMO_DIR) -DCMAKE_PREFIX_PATH=/opt/homebrew/opt/qt -DPKG_CONFIG_EXECUTABLE=/opt/homebrew/bin/pkg-config -DPULSELINK_LIB_DIR=$$PWD/$(BUILD_ROOT)/mac-arm64
	cmake --build $(QT_SESSION_DEMO_DIR)

$(PL_UNITEST): $(MAC_ARM64_DYLIB)
	$(MAKE) -C examples/pulselink_unitest PLATFORM=mac-arm64 SDK_ROOT=../..
```

- [x] **Step 5: Update Makefile export targets**

Rename `export-host` to `export-mac-arm64`:

```make
export-mac-arm64: mac-arm64-lib
	test -n "$(MAC_ARM64_EXPORT_DIR)"
	rm -rf "$(MAC_ARM64_EXPORT_DIR)"
	mkdir -p $(MAC_ARM64_EXPORT_DIR)/include $(MAC_ARM64_EXPORT_DIR)/lib $(MAC_ARM64_EXPORT_DIR)/examples/pulselink_unitest
	cp -R $(SDK_INCLUDE_DIR)/pulselink $(MAC_ARM64_EXPORT_DIR)/include/
	cp $(MAC_ARM64_DYLIB) $(MAC_ARM64_EXPORT_DIR)/lib/
	cp $(EXPORT_DEMO) $(MAC_ARM64_EXPORT_DIR)/examples/pulselink_unitest/
	@printf "Exported PulseLink SDK package to %s\n" "$(MAC_ARM64_EXPORT_DIR)"

export-all: export-doc export-mac-arm64 export-sigmastar export-android-arm export-android-aarch64
```

- [x] **Step 6: Update example Makefile defaults**

In `examples/pulselink_unitest/Makefile`, set:

```make
SDK_LIB_DIR ?= $(if $(wildcard $(SDK_ROOT_ABS)/lib/libpulselink.dylib $(SDK_ROOT_ABS)/lib/libpulselink.so),$(SDK_ROOT_ABS)/lib,$(SDK_ROOT_ABS)/sdk/build/mac-arm64)
PLATFORM ?= mac-arm64
```

### Task 3: Rewire build-all Commands

**Files:**
- Modify: `scripts/build-all`

- [x] **Step 1: Update usage text and command parser**

The accepted commands must be:

```bash
all|release|mac-arm64|sigmastar|android|android-arm|android-aarch64
```

Usage must not include `host`.

- [x] **Step 2: Rename build functions**

Replace `build_host` and `build_host_unitest` with:

```bash
build_mac_arm64() {
  log "Build mac-arm64 libpulselink.dylib"
  run_make mac-arm64-lib
}

build_mac_arm64_unitest() {
  log "Build mac-arm64 pulselink_unitest"
  run_make examples
}
```

- [x] **Step 3: Route Android through scripts/android-ndk**

Use:

```bash
"${ROOT_DIR}/scripts/android-ndk" arm all
"${ROOT_DIR}/scripts/android-ndk" arm -C examples/pulselink_unitest \
  PLATFORM=android/arm \
  SDK_ROOT=../.. \
  SDK_LIB_DIR=../../sdk/build/android/arm \
  LDFLAGS=-L../../sdk/build/android/arm \
  LDLIBS=-lpulselink
```

For aarch64 use `aarch64`, `android/aarch64`, and `../../sdk/build/android/aarch64`.

- [x] **Step 4: Update all command dispatch**

`all` runs:

```bash
build_mac_arm64
build_mac_arm64_unitest
build_sigmastar
build_sigmastar_unitest
build_android_arm
build_android_arm_unitest
build_android_aarch64
build_android_aarch64_unitest
```

`mac-arm64` runs only the two mac-arm64 build functions.

- [x] **Step 5: Update inspect paths**

Use these paths for mac-arm64:

```bash
inspect_file "${ROOT_DIR}/sdk/build/mac-arm64/libpulselink.dylib"
inspect_file "${ROOT_DIR}/examples/pulselink_unitest/build/mac-arm64/pulselink_mac_arm64_unitest"
```

Remove all `host` inspect cases.

- [x] **Step 6: Update export dispatch**

Use:

```bash
mac-arm64)
  run_make export-mac-arm64
  ;;
```

Remove the `host` export case.

### Task 4: Update Export Script And Remove Android Docker Wrapper

**Files:**
- Modify: `scripts/build-export`
- Delete: `scripts/android-docker`

- [x] **Step 1: Update build-export commands**

Accepted commands:

```bash
all|release|mac-arm64|sigmastar|android|android-arm|android-aarch64|export-only
```

Usage text should say:

```text
mac-arm64       Build mac-arm64 dynamic library, then export mac-arm64 package.
```

All-platform output should list:

```text
export/mac-arm64/
```

- [x] **Step 2: Remove obsolete Android Docker wrapper**

Run:

```bash
git rm scripts/android-docker
```

Expected: `scripts/android-docker` is staged as deleted.

### Task 5: Update Documentation And Ignore Rules

**Files:**
- Modify: `README.md`
- Modify: `.gitignore`
- Create: `docs/buildtools_setup.md`

- [x] **Step 1: Update `.gitignore`**

Remove this redundant obsolete line:

```text
buildtools/android/clang-r450784e/
```

Keep:

```text
buildtools/
```

- [x] **Step 2: Create buildtools setup documentation**

Create `docs/buildtools_setup.md`:

```markdown
# Build Tools Setup

## Supported Build Targets

- `mac-arm64`: macOS on Apple Silicon. Uses the local compiler and does not require `buildtools/`.
- `android-arm`: Android `armeabi-v7a`, API 21 or newer.
- `android-aarch64`: Android `arm64-v8a`, API 21 or newer.
- `sigmastar`: SigmaStar ARM target.

## Android NDK

Android builds use the local Android NDK directly. Docker is not used for Android.

Required NDK version:

```text
28.1.13356709
```

Default path:

```text
/Users/duchengli/Library/Android/sdk/ndk/28.1.13356709
```

If your NDK is elsewhere:

```bash
export ANDROID_NDK_DIR=/path/to/android/sdk/ndk/28.1.13356709
```

Verify Android builds:

```bash
scripts/build-all android --inspect
```

`buildtools/android/clang-r450784e` is obsolete and not required.

## SigmaStar Toolchain

SigmaStar builds still use Docker because the toolchain is a Linux x86_64 executable toolchain.

Default path:

```text
buildtools/sigmastar/arm-sigmastar-linux-uclibcgnueabihf-9.1.0
```

If the toolchain is elsewhere:

```bash
export SIGMASTAR_TOOLCHAIN_DIR=/path/to/arm-sigmastar-linux-uclibcgnueabihf-9.1.0
```

Verify SigmaStar builds:

```bash
scripts/build-all sigmastar --inspect
```

## Git Policy

`buildtools/` is intentionally ignored and should not be committed.
```

- [x] **Step 3: Update README build commands**

Replace `host` examples with `mac-arm64`:

```bash
./scripts/build-all mac-arm64
./scripts/build-all release
./scripts/build-all sigmastar
./scripts/build-all android
./scripts/build-all all
```

Outputs section must list `sdk/build/mac-arm64/libpulselink.dylib` and `examples/pulselink_unitest/build/mac-arm64/pulselink_mac_arm64_unitest`.

- [x] **Step 4: Update README Android section**

Replace references to `./buildtools/android/clang-r450784e` with the fixed NDK requirement:

```text
Android builds use Android NDK 28.1.13356709 from ANDROID_NDK_DIR or the default local SDK path.
```

### Task 6: Verification

**Files:**
- Verify generated outputs only; build artifacts remain ignored.

- [x] **Step 1: Verify host removal**

Run:

```bash
scripts/build-all host
```

Expected: exits with code `2` and prints `Unknown argument: host`.

- [x] **Step 2: Verify mac-arm64 build**

Run:

```bash
scripts/build-all mac-arm64 --clean --inspect
```

Expected: inspect shows Mach-O arm64 dylib and executable under `mac-arm64` paths.

- [x] **Step 3: Verify Android build**

Run:

```bash
scripts/build-all android --inspect
```

Expected: inspect shows Android 32-bit ARM and Android aarch64 shared libraries and unitest executables.

- [x] **Step 4: Verify SigmaStar build**

Run:

```bash
scripts/build-all sigmastar --inspect
```

Expected: inspect shows SigmaStar 32-bit ARM shared library and unitest executable.

- [x] **Step 5: Verify full build**

Run:

```bash
scripts/build-all all --inspect
```

Expected: all mac-arm64, SigmaStar, Android arm, and Android aarch64 outputs inspect successfully.

- [x] **Step 6: Check git status**

Run:

```bash
git status --short
```

Expected: source/script/docs changes are visible; ignored build output is not listed. Existing `?? pluselink_release.zip` may remain untracked.
