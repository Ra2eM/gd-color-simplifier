# GD Color Simplifier

An iOS-focused Geode mod for Geometry Dash 2.2091. The long-term goal is to
simplify colors on a selected level-editor build while preserving the objects'
appearance. The editor button currently performs read-only selection and color
configuration inspection; it does not change object colors, channels, HSV,
opacity, triggers, or unselected objects.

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
on-device verification are not included in this repository.

## Project files

- `CMakeLists.txt` defines the C++20 shared-library target and loads the SDK
  selected by `GEODE_SDK`.
- `mod.json` declares the Geode version, mod metadata, and supported game
  version/platform.
- `src/main.cpp` adds the editor button and concise inspection feedback.
- `src/EditorSelection.hpp` and `src/EditorSelection.cpp` collect and validate
  selected object references without modifying them.
- `src/ObjectColorInspector.hpp` and `src/ObjectColorInspector.cpp` snapshot
  selected objects' primary/secondary color configuration, channel IDs, HSV,
  opacity, and related color/group triggers. Dynamic trigger channels, copied
  colors, player-color channels, custom blending/sprites/glow, color and
  opacity groups, gradient references, nonstandard object classes, and
  pulse/legacy/area tint trigger targeting that cannot be resolved are
  conservatively classified as requiring special handling; unavailable,
  invalid, or unreadable configuration is marked unsupported.

## API references

- [Geometry Dash 2.2091 bindings](https://github.com/geode-sdk/bindings/blob/main/bindings/2.2091/GeometryDash.bro):
  `EditorUI::init`, its single- and multi-selection fields, and
  `LevelEditorLayer::getAllObjects`, `GameObject` color/group fields,
  `GJSpriteColor`, and `EffectGameObject`.
- [GameObject inline implementations](https://github.com/geode-sdk/bindings/blob/main/bindings/2.2091/inline/GameObject.cpp)
  and [EffectGameObject inline implementations](https://github.com/geode-sdk/bindings/blob/main/bindings/2.2091/inline/EffectGameObject.cpp):
  effective color mode defaults and legacy color-trigger channel mapping.
  `EffectGameObject::getTargetColorIndex()` has no iOS binding, so the inspector
  uses the same legacy-ID mapping from its verified inline implementation.
- [Generated Geometry Dash enums and object IDs](https://github.com/geode-sdk/bindings/tree/main/bindings/include/Geode):
  built-in color channels and the supported trigger IDs.
- [Geode SDK 6.1.0 modify API](https://github.com/geode-sdk/Geode/blob/v6.1.0/loader/include/Geode/modify/Modify.hpp)
  and [official minimal mod entry point](https://github.com/geode-sdk/template-mods/blob/main/minimal/src/main.cpp).
- [Geode SDK 6.1.0 notifications](https://github.com/geode-sdk/Geode/blob/v6.1.0/loader/include/Geode/ui/Notification.hpp),
  [CCArray](https://github.com/geode-sdk/Geode/blob/v6.1.0/loader/include/Geode/cocos/cocoa/CCArray.h),
  and [CCMenu](https://github.com/geode-sdk/Geode/blob/v6.1.0/loader/include/Geode/cocos/menu_nodes/CCMenu.h).

An iOS build cannot be verified without macOS, Xcode, the iPhoneOS SDK, and a
Geode SDK installation configured for that build environment.
