# PulseLink

PulseLink is a 1-to-1 media session SDK. It provides a TCP control client,
UDP media transport, encoded H264 video frame transport, audio frame transport,
receive callbacks, and packet/frame statistics.

The current local build machine is macOS on Apple Silicon (`mac-arm64`).
Android builds use the local Android NDK. SigmaStar builds use the SigmaStar
Linux x86_64 toolchain through Docker.

## Quick Start

First-time setup:

```bash
./scripts/sigmastar-docker build-image
```

Make sure Android NDK `28.1.13356709` is installed. If it is not in the default
SDK path, set `ANDROID_NDK_DIR`:

```bash
export ANDROID_NDK_DIR=/path/to/android/sdk/ndk/28.1.13356709
```

Run local tests:

```bash
make clean test
```

Build all supported targets and inspect the output binaries:

```bash
./scripts/build-all all --inspect
```

Toolchain details are documented in
[docs/buildtools_setup.md](docs/buildtools_setup.md).

## Simple API

Standard business integration should use the Simple API:

```c
#include "pulselink/pulselink_simple.h"
```

The Simple API is additive. The existing Core API in `pulselink.h` remains
available and unchanged for advanced control.

Simple API defaults:

```text
video = H264
audio = PCM S16LE, 48000 Hz, 1 channel
transport = UDP
server listen ip = 0.0.0.0
local media port = 0
handshake timeout = 3000 ms
server auto accepts incoming connections
server keeps one active connection; a new connection replaces the old one
```

Android AP side starts the server:

```c
pl_simple_server_t *server = NULL;
pl_simple_callbacks_t callbacks = {
    .on_connected = on_connected,
    .on_frame = on_frame,
    .on_disconnected = on_disconnected,
    .user_data = app,
};

pl_simple_server_start(9000, &callbacks, &server);
```

SigmaStar side connects as the client:

```c
pl_simple_client_t *client = NULL;

pl_simple_client_connect("192.168.4.1", 9000, &callbacks, &client);
```

After connected, both sides can send:

```c
pl_simple_server_send_h264(server, data, size, pts_us, keyframe);
pl_simple_server_send_pcm_s16le(server, data, size, pts_us);

pl_simple_client_send_h264(client, data, size, pts_us, keyframe);
pl_simple_client_send_pcm_s16le(client, data, size, pts_us);
```

Receive H264 and PCM through one frame callback:

```c
static void on_frame(void *user_data, const pl_simple_frame_t *frame) {
    if (frame->type == PL_SIMPLE_FRAME_H264) {
        /* video */
    } else if (frame->type == PL_SIMPLE_FRAME_PCM_S16LE) {
        /* audio */
    }
}
```

Stop with:

```c
pl_simple_client_disconnect(client);
pl_simple_server_stop(server);
```

Simple API uses asynchronous sending internally. The public send call packetizes
the frame and pushes RTP packets into the SDK send queue; the SDK send thread
performs the actual `sendto`. For PCM S16LE, callers may pass 10 ms or 20 ms
chunks. The Simple layer currently splits large PCM chunks into 960-byte,
10 ms RTP payloads for 48 kHz mono S16LE.

## Release Packages

The full release command builds the business delivery package for SigmaStar and
Android. It exports the original public headers, libraries, examples, and full
business API document:

```bash
./scripts/build-export release
```

The Simple API release command builds a smaller business delivery package. It
exports only the Simple API header, libraries, validation examples, and Simple
API document. It includes `mac-arm64` for local testing and prebuilds the
mac-arm64 Simple API examples into `export/<version>_simple/mac-arm64/lib/`:

```bash
./scripts/build-export release-simple
```

To publish a new SDK version, pass the version explicitly:

```bash
./scripts/build-export release <version>
./scripts/build-export release-simple <version>
```

Example:

```bash
./scripts/build-export release 1.0.1
./scripts/build-export release-simple 1.0.1
```

This validates the version, writes `VERSION`, builds the release package, and
commits the `VERSION` change after the package is created.

Release zip output:

```text
export/pulselink-<version>-release.zip
export/pulselink-<version>-release-simple.zip
```

Example:

```text
export/pulselink-1.0.1-release.zip
export/pulselink-1.0.1-release-simple.zip
```

Generated export files are not committed to git.

## Export Layout

Expanded package contents are grouped by SDK version:

```text
export/<version>/doc/
export/<version>/sigmastar/
export/<version>/android/arm/
export/<version>/android/aarch64/

export/<version>_simple/doc/
export/<version>_simple/mac-arm64/
export/<version>_simple/sigmastar/
export/<version>_simple/android/arm/
export/<version>_simple/android/aarch64/
```

The release zip keeps the same internal path layout:

```text
export/<version>/doc/pulselink_api_business_guide.html
export/<version>/sigmastar/
export/<version>/android/arm/
export/<version>/android/aarch64/
```

The Simple API release zip keeps this internal path layout:

```text
export/<version>_simple/doc/pulselink_simple_api_guide.html
export/<version>_simple/mac-arm64/
export/<version>_simple/sigmastar/
export/<version>_simple/android/arm/
export/<version>_simple/android/aarch64/
```

Each full platform export contains:

```text
include/pulselink/
lib/
examples/pulselink_unitest/
VERSION
manifest.txt
```

Each Simple API platform export contains:

```text
include/pulselink/pulselink_simple.h
lib/
examples/pulselink_simple_unittest/
examples/pulselink_simple_demo/
VERSION
manifest.txt
```

For each Simple API platform, `lib/` also contains prebuilt validation tools:

```text
pulselink_simple_<platform>_unittest
pulselink_simple_server_demo
pulselink_simple_client_demo
```

`manifest.txt` records the SDK version, git commit, build platform, and UTC
build timestamp.

## Versioning

The SDK release version is stored in the root `VERSION` file. It must use
numeric `MAJOR.MINOR.PATCH` format:

```text
1.0.1
```

Builds inject this version into `sdk/include/pulselink/pulselink.h` as:

```c
PULSELINK_VERSION
PULSELINK_VERSION_MAJOR
PULSELINK_VERSION_MINOR
PULSELINK_VERSION_PATCH
```

Runtime code can query the same string with:

```c
pl_get_version()
```

The signaling JSON `version` field is a protocol version and is independent of
the SDK release version.

## Build Targets

Supported `scripts/build-all` targets:

```text
mac-arm64
sigmastar
android-arm
android-aarch64
android
release
all
```

Common build commands:

```bash
./scripts/build-all mac-arm64
./scripts/build-all android
./scripts/build-all sigmastar
./scripts/build-all release
./scripts/build-all all --clean --inspect
```

Build outputs:

```text
sdk/build/mac-arm64/libpulselink.dylib
sdk/build/sigmastar/libpulselink.so
sdk/build/android/arm/libpulselink.so
sdk/build/android/aarch64/libpulselink.so
examples/pulselink_unitest/build/mac-arm64/pulselink_mac_arm64_unitest
examples/pulselink_unitest/build/sigmastar/pulselink_sigmastar_unitest
examples/pulselink_unitest/build/android/arm/pulselink_android_arm_unitest
examples/pulselink_unitest/build/android/aarch64/pulselink_android_aarch64_unitest
```

`release` builds SigmaStar, Android arm, and Android aarch64. It does not build
the local mac-arm64 package.

## Export Commands

`scripts/build-export` is the delivery entry point:

```bash
./scripts/build-export release
./scripts/build-export release-simple
./scripts/build-export release <version>
./scripts/build-export release-simple <version>
./scripts/build-export mac-arm64
./scripts/build-export android
./scripts/build-export sigmastar
./scripts/build-export all
./scripts/build-export export-only
```

`mac-arm64` export is intended for local SDK testing. Business release packages
come from `release`.

## Toolchains

`mac-arm64` uses the local macOS compiler and does not require `buildtools/`.

Android builds use Android NDK `28.1.13356709` from `ANDROID_NDK_DIR` or this
default path:

```text
/Users/duchengli/Library/Android/sdk/ndk/28.1.13356709
```

Android builds use the local NDK directly. They do not use Docker and do not
require the legacy Android clang directory under `buildtools/`.

SigmaStar builds use Docker because the SigmaStar toolchain is a Linux x86_64
toolchain. The default toolchain path is:

```text
buildtools/sigmastar/arm-sigmastar-linux-uclibcgnueabihf-9.1.0
```

If the toolchain is elsewhere:

```bash
export SIGMASTAR_TOOLCHAIN_DIR=/path/to/arm-sigmastar-linux-uclibcgnueabihf-9.1.0
```

Useful SigmaStar wrapper commands:

```bash
./scripts/sigmastar-docker build-image
./scripts/sigmastar-docker verify
./scripts/sigmastar-docker shell
./scripts/sigmastar-docker make . clean all inspect
```

## Local Tests

Run local tests on mac-arm64:

```bash
make clean test
```

The tests cover RTP packetization, H264 FU-A reassembly, audio payload
round-trip, and public API/version declaration compatibility.

Run the mac-arm64 Qt Simple demo:

```bash
make mac-arm64-lib qt-simple-demo
sdk/build/mac-arm64/qt_simple_demo/qt_simple_demo
```

The Qt Simple demo starts a local server and client in one window. It defaults
to media files under `examples/media/`, decodes received H264 with FFmpeg,
plays received PCM through the system audio device, and shows total bytes,
video fps/kbps, and audio pkt/s/kbps.

## SDK Scope

`libpulselink` provides:

- stable TCP control client for session offer/answer
- explicit accept/reject for incoming sessions
- SDK-assigned or caller-specified UDP media ports
- H264 video input as complete encoded NAL units
- PCM S16LE audio input for the Simple API; AAC, Opus, or PCM S16LE through Core API
- SDK-managed TCP control socket, UDP media socket, receive thread, and optional send thread
- receive callbacks for complete reconstructed frames
- packet/frame counters through `pl_session_get_stats`

It does not implement NAT traversal, encryption, retransmission, congestion
control, jitter buffer, codec encode/decode, or SigmaStar media SDK integration.
Core API Opus/AAC paths currently transport caller-provided encoded frames as
RTP payloads; the SDK does not perform Opus/AAC encode or decode.

## More Docs

- [Build tools setup](docs/buildtools_setup.md)
- [Business API guide](docs/pulselink_api_business_guide.html)
- [Project architecture](docs/pulselink_project_architecture.md)
- [Technical document](docs/pulselink_technical_document.md)
