# Version Management Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add SDK release version management driven by a single root `VERSION` file, expose that version to SDK consumers, and include version metadata in exported packages.

**Architecture:** `VERSION` is the only source of truth. `Makefile` validates and parses it, then injects version defines into every C compile. Export targets copy `VERSION` and generate a small `manifest.txt`; `scripts/build-export` creates versioned zip archives for package commands.

**Tech Stack:** Make, Bash, C public API, macOS/Android/SigmaStar C compilers, Git metadata.

---

## File Structure

- Create `VERSION`: repository release version source.
- Modify `Makefile`: validate/parse `VERSION`, inject `PULSELINK_VERSION*` defines, generate package metadata, copy `VERSION`, and create `manifest.txt` in each export directory.
- Modify `sdk/include/pulselink/pulselink.h`: add version macros and `pl_get_version()`.
- Modify `sdk/src/pl.c`: implement `pl_get_version()`.
- Modify `sdk/tests/test_api.c`: assert macro/runtime version consistency.
- Modify `scripts/build-export`: read `VERSION`, validate it, and create versioned zip archives for build/export commands.
- Modify `README.md`: add concise Versioning section.

### Task 1: Version Source And Public SDK API

**Files:**
- Create: `VERSION`
- Modify: `sdk/include/pulselink/pulselink.h`
- Modify: `sdk/src/pl.c`
- Modify: `sdk/tests/test_api.c`

- [x] **Step 1: Add root VERSION file**

Create `VERSION`:

```text
1.0.0
```

- [x] **Step 2: Add public version macros and function declaration**

In `sdk/include/pulselink/pulselink.h`, after `PL_API` and before public typedefs, add fallback macros that can be overridden by the build:

```c
#ifndef PULSELINK_VERSION_MAJOR
#define PULSELINK_VERSION_MAJOR 0
#endif

#ifndef PULSELINK_VERSION_MINOR
#define PULSELINK_VERSION_MINOR 0
#endif

#ifndef PULSELINK_VERSION_PATCH
#define PULSELINK_VERSION_PATCH 0
#endif

#ifndef PULSELINK_VERSION
#define PULSELINK_VERSION "0.0.0"
#endif
```

Near the other public function declarations, before `pl_client_init`, add:

```c
PL_API const char *pl_get_version(void);
```

- [x] **Step 3: Implement runtime version query**

In `sdk/src/pl.c`, after the includes and before helper functions, add:

```c
const char *pl_get_version(void) {
    return PULSELINK_VERSION;
}
```

- [x] **Step 4: Add API test assertions**

In `sdk/tests/test_api.c`, include `<string.h>` if not already present, then add a test block in `main()`:

```c
    if (strcmp(pl_get_version(), PULSELINK_VERSION) != 0) {
        fprintf(stderr, "pl_get_version mismatch: %s != %s\n",
                pl_get_version(), PULSELINK_VERSION);
        return 1;
    }
    if (PULSELINK_VERSION_MAJOR != 1 ||
        PULSELINK_VERSION_MINOR != 0 ||
        PULSELINK_VERSION_PATCH != 0) {
        fprintf(stderr, "unexpected PulseLink version macros: %d.%d.%d\n",
                PULSELINK_VERSION_MAJOR,
                PULSELINK_VERSION_MINOR,
                PULSELINK_VERSION_PATCH);
        return 1;
    }
```

Place it after existing compile/API compatibility checks and before the final success return.

- [x] **Step 5: Verify API version test fails before Makefile injection**

Run:

```bash
make clean test
```

Expected before Task 2: `test_api` fails because fallback macros are `0.0.0`.

### Task 2: Build-Time Version Injection

**Files:**
- Modify: `Makefile`

- [x] **Step 1: Add VERSION validation and parsing**

Near the top of `Makefile`, after tool variables, add:

```make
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
```

- [x] **Step 2: Inject version defines into C compiles**

After the existing `CPPFLAGS ?= -I$(SDK_INCLUDE_DIR) -I$(SDK_SRC_DIR)`, add:

```make
CPPFLAGS += -DPULSELINK_VERSION_MAJOR=$(PULSELINK_VERSION_MAJOR)
CPPFLAGS += -DPULSELINK_VERSION_MINOR=$(PULSELINK_VERSION_MINOR)
CPPFLAGS += -DPULSELINK_VERSION_PATCH=$(PULSELINK_VERSION_PATCH)
CPPFLAGS += -DPULSELINK_VERSION=\"$(PULSELINK_VERSION)\"
```

- [x] **Step 3: Verify version injection**

Run:

```bash
make clean test
```

Expected: `test_rtp` and `test_api` both pass.

- [x] **Step 4: Verify invalid VERSION fails**

Run:

```bash
cp VERSION /tmp/pulselink.VERSION.bak
printf '1.0\n' > VERSION
make -n mac-arm64-lib
cp /tmp/pulselink.VERSION.bak VERSION
```

Expected: `make -n mac-arm64-lib` fails with `VERSION must use MAJOR.MINOR.PATCH format`. Restore `VERSION` immediately afterward.

### Task 3: Export Package Metadata

**Files:**
- Modify: `Makefile`

- [x] **Step 1: Add manifest helper variables**

Near export variables in `Makefile`, add:

```make
GIT_COMMIT := $(shell git rev-parse --short HEAD 2>/dev/null || printf unknown)
BUILD_TIMESTAMP_UTC := $(shell date -u +%Y-%m-%dT%H:%M:%SZ)
```

- [x] **Step 2: Add manifest writer macro**

Before export targets, add:

```make
define write_manifest
	@printf "sdk_version=%s\n" "$(PULSELINK_VERSION)" > "$(1)/manifest.txt"
	@printf "git_commit=%s\n" "$(GIT_COMMIT)" >> "$(1)/manifest.txt"
	@printf "build_platform=%s\n" "$(2)" >> "$(1)/manifest.txt"
	@printf "build_timestamp_utc=%s\n" "$(BUILD_TIMESTAMP_UTC)" >> "$(1)/manifest.txt"
endef
```

- [x] **Step 3: Copy VERSION and manifest in generic export**

In `export`, after copying the library and demo files, add:

```make
	cp $(VERSION_FILE) $(EXPORT_DIR)/
	$(call write_manifest,$(EXPORT_DIR),$(PLATFORM))
```

- [x] **Step 4: Copy VERSION and manifest in platform exports**

Add matching lines to `export-mac-arm64`, `export-sigmastar`, `export-android-arm`, and `export-android-aarch64`:

```make
	cp $(VERSION_FILE) $(MAC_ARM64_EXPORT_DIR)/
	$(call write_manifest,$(MAC_ARM64_EXPORT_DIR),mac-arm64)
```

Use each target's export dir and platform string:

```text
sigmastar
android-arm
android-aarch64
```

- [x] **Step 5: Verify mac-arm64 export metadata**

Run:

```bash
scripts/build-export mac-arm64
test -f export/mac-arm64/VERSION
test -f export/mac-arm64/manifest.txt
cat export/mac-arm64/VERSION
cat export/mac-arm64/manifest.txt
```

Expected: `VERSION` contains `1.0.0`, and manifest contains `sdk_version=1.0.0`, `git_commit=...`, `build_platform=mac-arm64`, and `build_timestamp_utc=...`.

### Task 4: Versioned Export Archives

**Files:**
- Modify: `scripts/build-export`

- [x] **Step 1: Add VERSION loading and validation**

After `SCRIPT_DIR`, add:

```bash
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
VERSION_FILE="${ROOT_DIR}/VERSION"
SDK_VERSION="$(cat "${VERSION_FILE}")"

if [[ ! "${SDK_VERSION}" =~ ^[0-9]+\\.[0-9]+\\.[0-9]+$ ]]; then
  echo "Invalid SDK version in ${VERSION_FILE}: ${SDK_VERSION}" >&2
  exit 1
fi
```

- [x] **Step 2: Add zip helper**

Before command dispatch, add:

```bash
zip_dir() {
  local name="$1"
  local dir="$2"
  local archive="${ROOT_DIR}/pulselink-${SDK_VERSION}-${name}.zip"
  if [[ ! -d "${dir}" ]]; then
    echo "Missing export directory: ${dir}" >&2
    return 1
  fi
  rm -f "${archive}"
  (cd "${ROOT_DIR}/export" && zip -qr "${archive}" "$(basename "${dir}")")
  printf "Created %s\n" "${archive}"
}

zip_release() {
  local archive="${ROOT_DIR}/pulselink-${SDK_VERSION}-release.zip"
  rm -f "${archive}"
  (cd "${ROOT_DIR}" && zip -qr "${archive}" export/doc export/sigmastar export/android)
  printf "Created %s\n" "${archive}"
}
```

- [x] **Step 3: Replace exec dispatch with post-export archive creation**

Replace the `exec "${SCRIPT_DIR}/build-all"...` dispatch with command-specific calls so archive creation can run afterward:

```bash
  all)
    shift || true
    "${SCRIPT_DIR}/build-all" all --export "$@"
    zip_dir "mac-arm64" "${ROOT_DIR}/export/mac-arm64"
    zip_release
    ;;
  release)
    shift || true
    "${SCRIPT_DIR}/build-all" release --export "$@"
    zip_release
    ;;
  mac-arm64)
    shift || true
    "${SCRIPT_DIR}/build-all" mac-arm64 --export "$@"
    zip_dir "mac-arm64" "${ROOT_DIR}/export/mac-arm64"
    ;;
  sigmastar)
    shift || true
    "${SCRIPT_DIR}/build-all" sigmastar --export "$@"
    zip_dir "sigmastar" "${ROOT_DIR}/export/sigmastar"
    ;;
  android)
    shift || true
    "${SCRIPT_DIR}/build-all" android --export "$@"
    zip_dir "android-arm" "${ROOT_DIR}/export/android/arm"
    zip_dir "android-aarch64" "${ROOT_DIR}/export/android/aarch64"
    ;;
  android-arm)
    shift || true
    "${SCRIPT_DIR}/build-all" android-arm --export "$@"
    zip_dir "android-arm" "${ROOT_DIR}/export/android/arm"
    ;;
  android-aarch64)
    shift || true
    "${SCRIPT_DIR}/build-all" android-aarch64 --export "$@"
    zip_dir "android-aarch64" "${ROOT_DIR}/export/android/aarch64"
    ;;
```

Keep `export-only`, but after `make -C "${ROOT_DIR}" export-all "$@"`, create `mac-arm64` and `release` archives:

```bash
    make -C "${ROOT_DIR}" export-all "$@"
    zip_dir "mac-arm64" "${ROOT_DIR}/export/mac-arm64"
    zip_release
```

- [x] **Step 4: Verify versioned mac-arm64 archive**

Run:

```bash
scripts/build-export mac-arm64
test -f pulselink-1.0.0-mac-arm64.zip
unzip -l pulselink-1.0.0-mac-arm64.zip | rg 'VERSION|manifest.txt'
```

Expected: archive exists and lists `mac-arm64/VERSION` and `mac-arm64/manifest.txt`.

### Task 5: Documentation

**Files:**
- Modify: `README.md`

- [x] **Step 1: Add README Versioning section**

Add after the unified build/export section:

```markdown
## Versioning

The SDK release version is stored in the root `VERSION` file. It uses numeric
`MAJOR.MINOR.PATCH` format, for example:

```text
1.0.0
```

Builds inject this version into `pulselink.h` as `PULSELINK_VERSION`,
`PULSELINK_VERSION_MAJOR`, `PULSELINK_VERSION_MINOR`, and
`PULSELINK_VERSION_PATCH`. Runtime code can query the same string with
`pl_get_version()`.

Exported packages include `VERSION` and `manifest.txt`. `scripts/build-export`
also creates versioned archives such as:

```text
pulselink-1.0.0-release.zip
pulselink-1.0.0-mac-arm64.zip
```

The signaling JSON `version` field is a protocol version and is independent of
the SDK release version.
```

- [x] **Step 2: Verify docs mention version flow**

Run:

```bash
rg -n "Versioning|PULSELINK_VERSION|pl_get_version|manifest.txt|pulselink-1.0.0" README.md
```

Expected: all terms are found.

### Task 6: Final Verification

**Files:**
- Verify source and generated outputs only; build/export artifacts remain ignored except versioned zips are untracked unless explicitly added later.

- [x] **Step 1: Syntax checks**

Run:

```bash
bash -n scripts/build-export scripts/build-all scripts/android-ndk
git diff --check
```

Expected: both commands pass.

- [x] **Step 2: Unit tests**

Run:

```bash
make clean test
```

Expected: `test_rtp` and `test_api` pass.

- [x] **Step 3: Full build inspect**

Run:

```bash
scripts/build-all all --inspect
```

Expected: mac-arm64, SigmaStar, Android arm, and Android aarch64 outputs inspect successfully.

- [x] **Step 4: Export verification**

Run:

```bash
scripts/build-export mac-arm64
scripts/build-export release
test -f pulselink-1.0.0-mac-arm64.zip
test -f pulselink-1.0.0-release.zip
find export -name VERSION -o -name manifest.txt
```

Expected: versioned archives exist; exported platform directories contain `VERSION` and `manifest.txt`.

- [x] **Step 5: Git status**

Run:

```bash
git status --short
```

Expected: source/doc/script changes are visible before commit; generated export output and zip archives may be untracked/ignored. Existing `?? pluselink_release.zip` may remain untracked.
