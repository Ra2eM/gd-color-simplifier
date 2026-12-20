# GD Color Simplifier

An iOS-focused Geode mod for Geometry Dash 2.2091 that simplifies colors on a selected level-editor build while preserving the objects' appearance.

## Features

- **Master Channel Discovery**: Automatically scans the entire level from channel 999 down to 1 to find a safe, unoccupied master channel.
- **Color Preservation**: Converts selected objects to the master channel while recalculating and preserving HSV adjustments, absolute saturation/brightness, hue wrapping, numeric clamping, and opacities.
- **Conversion Transaction & Rollback**: Snapshots all selected objects prior to conversion. If any error occurs during transformation, all modifications are automatically rolled back to prevent partial/corrupted builds.
- **Preview Confirmation UI**: Displays a pre-conversion preview dialog showing selected objects count, supported vs. unsupported counts, master channel ID, and skip reasons with Confirm and Cancel actions.
- **Built-in Unit Tests**: Includes verified unit tests for hue wrapping, absolute saturation/brightness clamping, and channel discovery logic.

## Supported vs. Unsupported Configurations

### Supported
- Static objects with standard primary and secondary color slots.
- Objects with relative or absolute HSV color adjustments.
- Objects referencing valid standard color channels (1-999).

### Safely Skipped / Unsupported
- Animated color dependencies and dynamic pulse triggers.
- Trigger-dependent colors or unresolved copy-color relationships.
- Gradient-dependent references, player-color channels (P1/P2), custom blending, and special non-standard object classes.

## Build and Testing

- **Geode SDK**: 6.1.0
- **Game**: Geometry Dash 2.2091
- **Platform**: iOS ARM64 (C++20)
- **Compilation**: Static code checks and C++ unit tests passed successfully. iOS runtime testing requires physical device compilation via Xcode and Geode CLI.
