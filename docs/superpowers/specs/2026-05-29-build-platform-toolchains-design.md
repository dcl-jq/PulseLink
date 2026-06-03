# PulseLink Build Platform And Toolchain Design

## Goal

Make supported build targets explicit and easy for new developers to set up.
The build should no longer depend on an undocumented Android clang directory
under `buildtools/`. Android builds should use a fixed Android NDK version
directly. The local macOS build target should be named `mac-arm64` instead of
the ambiguous `host`.

## Supported Platforms

The supported platform names are:

- `mac-arm64`: current development machine, macOS on Apple Silicon.
- `sigmastar`: SigmaStar ARM target.
- `android-arm`: Android 32-bit ARM, `armeabi-v7a`.
- `android-aarch64`: Android 64-bit ARM, `arm64-v8a`.
- `android`: convenience target that builds `android-arm` and
  `android-aarch64`.
- `all`: builds `mac-arm64`, `sigmastar`, `android-arm`, and
  `android-aarch64`.

The previous `host` command and platform name will be removed. It will not be
kept as a compatibility alias.

## Output Layout

The macOS Apple Silicon build moves from `host` paths to `mac-arm64` paths:

```text
sdk/build/mac-arm64/libpulselink.dylib
examples/pulselink_unitest/build/mac-arm64/pulselink_mac_arm64_unitest
```

Android and SigmaStar outputs keep their current target-specific paths:

```text
sdk/build/sigmastar/libpulselink.so
sdk/build/android/arm/libpulselink.so
sdk/build/android/aarch64/libpulselink.so
examples/pulselink_unitest/build/sigmastar/pulselink_sigmastar_unitest
examples/pulselink_unitest/build/android/arm/pulselink_android_arm_unitest
examples/pulselink_unitest/build/android/aarch64/pulselink_android_aarch64_unitest
```

## Android Toolchain

Android builds run on the local development machine and do not use Docker.
They use the Android NDK directly.

The required NDK version is:

```text
28.1.13356709
```

The default NDK path is:

```text
/Users/duchengli/Library/Android/sdk/ndk/28.1.13356709
```

Developers can override the path with `ANDROID_NDK_DIR`, but the script must
verify that the selected NDK has version `28.1.13356709`.

The Android build uses NDK-provided compiler wrappers:

```text
armv7a-linux-androideabi21-clang
aarch64-linux-android21-clang
llvm-readelf
```

The Android API level remains `21`, so generated executables and shared
libraries target Android 5.0 or newer.

The legacy Android clang directory under `buildtools/android/` is no longer required.

## SigmaStar Toolchain

SigmaStar builds continue to use Docker because the SigmaStar toolchain is a
Linux x86_64 executable toolchain and cannot run directly on macOS arm64.

The expected default path remains:

```text
buildtools/sigmastar/arm-sigmastar-linux-uclibcgnueabihf-9.1.0
```

Developers can override it with `SIGMASTAR_TOOLCHAIN_DIR`.

## Build Entry Points

The main entry point remains `scripts/build-all`.

Supported commands:

```bash
scripts/build-all mac-arm64
scripts/build-all sigmastar
scripts/build-all android
scripts/build-all android-arm
scripts/build-all android-aarch64
scripts/build-all all
```

`scripts/build-all host` should fail as an unknown command after this change.

Android-specific implementation should use the local NDK wrapper.
The preferred script name is `scripts/android-ndk`, called by `scripts/build-all`.

## New Developer Documentation

Documentation should explain:

- `mac-arm64` builds require only the local macOS compiler toolchain.
- Android builds require Android NDK `28.1.13356709`.
- SigmaStar builds require the SigmaStar toolchain under `buildtools/sigmastar`
  or `SIGMASTAR_TOOLCHAIN_DIR`.
- `buildtools/` remains ignored and should not be committed.
- The legacy Android clang directory under `buildtools/android/` is obsolete.

## Verification

Verification commands:

```bash
scripts/build-all mac-arm64 --inspect
scripts/build-all android --inspect
scripts/build-all sigmastar --inspect
scripts/build-all all --inspect
```

Expected architecture checks:

- `mac-arm64`: Mach-O arm64 dylib and executable.
- `sigmastar`: 32-bit ARM ELF for SigmaStar.
- `android-arm`: 32-bit ARM ELF with Android linker.
- `android-aarch64`: 64-bit ARM ELF with Android linker64.
