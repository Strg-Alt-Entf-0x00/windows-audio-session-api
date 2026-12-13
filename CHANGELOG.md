# Changelog

Notable project changes are recorded here. Entries remain under `Unreleased`
until included in a versioned release.

## [Unreleased]

### Changed

- Standardize the Windows build, format-converter tests, installation, and CI.
- Install the changelog with the project documentation.
- Use the PolyForm Noncommercial License 1.0.0 consistently.

## [0.9.2]

### Added

- C++20 WASAPI support for low-latency audio clients, event-driven callbacks,
  device enumeration and hot-plug monitoring.
- MMCSS scheduling, audio-session events, peak metering, and format conversion.
- Examples, a format-converter test, and an installable CMake target.
