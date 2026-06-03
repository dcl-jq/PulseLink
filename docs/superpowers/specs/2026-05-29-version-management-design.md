# PulseLink Version Management Design

## Goal

Add SDK release version management driven by a single repository-level `VERSION`
file. The version must be visible to SDK consumers, included in exported
packages, and reflected in release archive names.

This design covers SDK release versions and build artifact versions. It does not
change the signaling protocol `version` field, which remains an independent wire
protocol version.

## Version Source

The root `VERSION` file is the only source of truth for the SDK release version.
It uses a strict three-part semantic version format:

```text
1.0.0
```

Build scripts and generated artifacts read this file. Release managers update it
before cutting a new SDK release.

## Public SDK Surface

The public header `sdk/include/pulselink/pulselink.h` will expose compile-time
version constants:

```c
#define PULSELINK_VERSION_MAJOR 1
#define PULSELINK_VERSION_MINOR 0
#define PULSELINK_VERSION_PATCH 0
#define PULSELINK_VERSION "1.0.0"
```

The SDK will also expose a runtime query function:

```c
const char *pl_get_version(void);
```

`pl_get_version()` returns the same string as `PULSELINK_VERSION`.

## Build Integration

The top-level `Makefile` reads `VERSION` and parses major, minor, and patch
components. It injects these values through compiler definitions so mac-arm64,
SigmaStar, and Android builds all use the same version.

Invalid or missing version data should fail the build early with a clear error.
The accepted format is `MAJOR.MINOR.PATCH` with numeric components only.

## Export Integration

Exported SDK packages include:

- `VERSION`, copied from the repository root.
- `manifest.txt`, generated during export.

The manifest records:

- SDK version.
- Git commit hash.
- Build platform.
- Build timestamp in UTC.

Release archive names include the version:

```text
pulselink-1.0.0-release.zip
pulselink-1.0.0-mac-arm64.zip
```

`scripts/build-export` remains the delivery entry point and reads `VERSION`
directly. Existing platform export directories can keep their current layout;
the version is added inside each package and archive name.

## Documentation

`README.md` will include a short "Versioning" section explaining:

- How to update `VERSION`.
- How to build and export versioned packages.
- That SDK release versioning is separate from signaling protocol versioning.

## Testing And Verification

Tests will cover:

- `PULSELINK_VERSION` matches `pl_get_version()`.
- Version macros are available to SDK consumers.
- Invalid `VERSION` content fails build or export before producing packages.

Verification commands:

```bash
make test
scripts/build-all all --inspect
scripts/build-export mac-arm64
scripts/build-export release
```

Export verification checks that generated packages contain `VERSION` and
`manifest.txt`, and that archive names include the SDK version.
