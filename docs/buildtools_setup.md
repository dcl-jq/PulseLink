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
