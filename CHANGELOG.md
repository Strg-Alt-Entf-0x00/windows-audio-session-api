# Changelog

Notable project changes are recorded here. Entries remain under `Unreleased`
until included in a versioned release.

## [Unreleased]

### Changed

- Moved the infrastructure microbenchmark to `benchmarks/` and made it
  independently opt-in with `WASAPI_BUILD_BENCHMARKS` (or `build.ps1 -Benchmarks`).

### Fixed

- Include `mmdeviceapi.h` before `functiondiscoverykeys_devpkey.h` so the
  Windows SDK property-key declarations are available.
- Enable MSVC's conforming preprocessor for the C++20 `__VA_OPT__` logging macros.

## [1.0.0]

### Added

- Platform-independent `FormatNegotiationEngine` (`wasapi/format_negotiation.h`)
  with distinct Shared and Exclusive negotiation strategies, explicit
  `FormatNegotiationPolicy`, speaker `ChannelMask` validation, opt-in/opt-out
  Shared-mode `AUTOCONVERTPCM`, and transparent `NegotiatedFormat` reporting.
- `Int24Packed` (24-bit 3-byte S24_3LE) sample format and conversion routines.
- `IAudioClient3::GetSharedModeEnginePeriod` / `InitializeSharedAudioStream`
  low-latency Shared Mode initialization with graceful fallback.
- Exclusive Mode `AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED` alignment retry protocol
  and legacy `WAVEFORMATEX` driver fallback.
- Lock-free, cache-line-aligned SPSC `AudioRingBuffer` (`wasapi/audio_ring_buffer.h`)
  with zero-copy span access and atomic overrun/underrun counters.
- `ClockDriftMonitor`, `DuplexClockSynchronizer`, and `RoundTripLatency`
  (`wasapi/clock_sync.h`) plus native `IAudioClockAdjustment` support via
  `Device::setSampleRate()`.
- `Device::getLatencyInfo()`, `Device::getStatistics()`, `Device::resetStatistics()`,
  `Device::isStreamHealthy()`, `Device::reopen()`, and `Device::switchDevice()`.
- `StreamRecoveryPlanner` (`wasapi/stream_recovery.h`) for deterministic hot-plug,
  default-device, and session-disconnect recovery with exponential backoff.
- `DeviceEnumerator::getDeviceCapabilities()`, `DeviceEnumerator::isFormatSupported()`,
  and `DeviceRole` selection across enumeration APIs.
- Unit tests for format negotiation, SPSC ring buffer concurrency, clock drift &
  duplex synchronization, and stream recovery, plus reproducible infrastructure
  microbenchmarks (`tests/benchmarks/bench_audio_infra.cpp`).

### Changed

- Clean v1.0.0 API: `AudioCallback` now delivers `const AudioCallbackInfo&`
  (hardware QPC 100-ns timestamp, device position, discontinuity/silent flags),
  and `SessionEventCallback` delivers `const SessionEventInfo&` with explicit
  `DisconnectReason`.
- Real-time audio thread now initializes COM properly (`COINIT_MULTITHREADED`),
  manages MMCSS (`Pro Audio` + `AVRT_PRIORITY_CRITICAL`) with thread-local RAII,
  exits cleanly on `AUDCLNT_E_DEVICE_INVALIDATED` / service stops without spinning,
  and bounds-checks packet chunks against pre-allocated buffers.
- `Device::deviceInfo().id` always reports the resolved IMMDevice endpoint ID.
- `Device::getPosition()` uses overflow-safe clock-tick scaling and the active
  negotiated sample rate.
- `DeviceWatcher` and `SessionEventSink` synchronize callback deactivation to
  eliminate shutdown races and resolve actual `DeviceType`, `DeviceRole`, and
  `DeviceState`.
- `ComInitializer` correctly calls `CoUninitialize()` for both `S_OK` and `S_FALSE`.
- Replaced GNU `##__VA_ARGS__` macro extension with standard C++20 `__VA_OPT__`.

## [0.9.2]

### Added

- C++20 WASAPI support for low-latency audio clients, event-driven callbacks,
  device enumeration and hot-plug monitoring.
- MMCSS scheduling, audio-session events, peak metering, and format conversion.
- Examples, a format-converter test, and an installable CMake target.
