# Changelog

Notable project changes are recorded here. Entries remain under `Unreleased`
until included in a versioned release.

## [Unreleased]

### Changed

- Use project-scoped example and test options, and keep install/package rules
  local to standalone WASAPI builds so optional consumers do not inherit them.

### Added

- x86, x64, and ARM64 build configurations with architecture-specific ZIP
  packages and exported CMake targets.
- An installed-package consumer test and public type validation tests.

### Changed

- Align the README with the implemented API, build options, and test coverage.
- Keep audio examples bounded and avoid blocking or allocating in audio callbacks.
- Place unit tests under `tests/unit/` and run the CI matrix on Windows Server 2022.
- Use the PolyForm Noncommercial License 1.0.0 consistently.

## [0.9.2]

### Added

- C++20 WASAPI support for low-latency audio clients, event-driven callbacks,
  device enumeration and hot-plug monitoring.
- MMCSS scheduling, audio-session events, peak metering, and format conversion.
- Examples, a format-converter test, and an installable CMake target.
