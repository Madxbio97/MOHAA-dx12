# Changelog

All notable changes are documented here. This project follows [Semantic Versioning](https://semver.org/).

## [Unreleased]

### Added

- Focused unit tests for renderer utility and frame-upload boundary handling.
- HLSL smoke tests for every DirectX 12 pipeline shader entry point.
- Frame-pacing, shadow-pass, light-query cache, and collision-trace counters in the diagnostics overlay.
- Strict MSVC warning checks for the DirectX 12 module sources.

### Changed

- Centralized shared string and frame-upload helpers in a dedicated utility module.
- Matched sun-shadow projection to the active sky lighting profile.
- Staggered stable shadow-cascade refreshes and cached nearby effect-light queries to flatten frame-time spikes.
- Reduced shadow filtering from thirteen comparison samples to a weighted five-sample kernel and blended cascade transitions.

### Fixed

- Kept water-reflection layers visible at every camera distance and angle, rendered them after the upper water layers, and decoupled their planar mirror projection from scene geometry normals.
- Prevented integer overflow from bypassing scene vertex and GPU upload capacity checks.
- Removed unsafe bounded string copies from the font-loading path.
- Corrected legacy shadow bias defaults that detached shadows from their casters.
- Included presentation and GPU fence stalls in the reported frame time.
- Preserved user lighting and shadow cvar choices instead of forcing renderer defaults at startup.

## [0.1.0] - 2026-07-13

### Added

- Initial standalone DirectX 12 renderer implementation.
- Windows x64 CI and tag-driven release packaging.
