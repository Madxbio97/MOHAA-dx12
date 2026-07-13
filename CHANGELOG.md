# Changelog

All notable changes are documented here. This project follows [Semantic Versioning](https://semver.org/).

## [Unreleased]

### Added

- Focused unit tests for renderer utility and frame-upload boundary handling.
- Strict MSVC warning checks for the DirectX 12 module sources.

### Changed

- Centralized shared string and frame-upload helpers in a dedicated utility module.

### Fixed

- Prevented integer overflow from bypassing scene vertex and GPU upload capacity checks.
- Removed unsafe bounded string copies from the font-loading path.

## [0.1.0] - 2026-07-13

### Added

- Initial standalone DirectX 12 renderer implementation.
- Windows x64 CI and tag-driven release packaging.
