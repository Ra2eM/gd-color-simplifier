# GD Color Simplifier

An iOS-focused Geode mod scaffold for Geometry Dash 2.2091. The planned mod
will simplify colors on a selected level-editor build while preserving the
objects' appearance. This milestone contains only the project scaffold: it does
not add editor controls or color-changing behavior.

## Requirements

- Geometry Dash 2.2091 with Geode 6.1.0
- Geode SDK 6.1.0 installed and `GEODE_SDK` set to its directory
- Geode CLI
- macOS with Xcode and the iOS SDK for an iOS build (the Geode CLI does not
  support cross-compiling to iOS from Linux or Windows)
- CMake 3.25 or newer and a C++20-capable toolchain

The manifest declares only the iOS target. Geode's SDK CMake files select
`arm64` and the iOS SDK when configured for iOS; do not use Android or Windows
toolchain settings for this target.

## Build

From the project directory on macOS, with the required SDK and CLI configured:

```sh
geode build --platform ios
```

The CLI configures and builds the project through CMake. The resulting mod
package is written under the platform build directory. Device installation and
runtime behavior are outside the scope of this scaffold.

## Project files

- `CMakeLists.txt` defines the C++20 shared-library target and loads the SDK
  selected by `GEODE_SDK`.
- `mod.json` declares the Geode version, mod metadata, and supported game
  version/platform.
- `src/main.cpp` is the minimal Geode mod entry point.

An iOS build cannot be verified without macOS, Xcode, the iPhoneOS SDK, and a
Geode SDK installation configured for that build environment.