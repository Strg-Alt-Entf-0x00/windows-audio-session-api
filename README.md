# WASAPI

[![Version](https://img.shields.io/badge/version-1.0.0-blue.svg)](https://github.com/Strg-Alt-Entf-0x00/windows-audio-session-api)
[![License](https://img.shields.io/badge/license-PolyForm%20Noncommercial-blue.svg)](LICENSE)
[![CI](https://img.shields.io/badge/CI-Windows%20x86%20%7C%20x64%20%7C%20ARM64-brightgreen.svg)](.github/workflows/ci.yml)
[![C++](https://img.shields.io/badge/C++-20-orange.svg)](https://isocpp.org/)

WASAPI is a standalone, native Windows 10/11 C++20 audio infrastructure library
built directly on Microsoft Core Audio APIs (`IAudioClient3`, `IMMDeviceEnumerator`,
`IMMNotificationClient`, `IAudioClock`, `IAudioClockAdjustment`, `IAudioSessionEvents`,
`IAudioMeterInformation`, MMCSS).

## Architectural Scope

This library intentionally provides **audio I/O infrastructure only** — zero
mandatory third-party dependencies and no bundled DSP or ML processing engines.
Components such as AEC, Noise Suppression, AGC, VAD, or external resamplers
remain independent libraries that build cleanly on top of `wasapi`.

## Key Capabilities

- **Playback, Capture, and Loopback Capture** (Windows 10 1703+ event-driven loopback)
- **Low-Latency Shared Mode (`IAudioClient3`)** using `GetSharedModeEnginePeriod` /
  `InitializeSharedAudioStream` with automatic fallback to `IAudioClient::Initialize`
- **Exclusive Mode** with official `AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED` hardware
  alignment handling and legacy `WAVEFORMATEX` driver fallback
- **Transparent Audio Format Negotiation (`FormatNegotiationEngine`)**
  - Supports `Float32`, `Int16`, `Int24` (S24_32LE), `Int24Packed` (S24_3LE), and `Int32`
  - Sample rates from 8 kHz to 384 kHz, 1–32 channels, explicit speaker channel masks
  - Separate Shared and Exclusive negotiation strategies
  - Opt-in/opt-out Windows Shared-Mode `AUTOCONVERTPCM` (disable when using an external resampler)
  - Zero silent format changes: `Device::negotiatedFormat()` reports every difference explicitly
- **Real-Time Audio Path**
  - Event-driven MMCSS `"Pro Audio"` thread (`AVRT_PRIORITY_CRITICAL`) with proper thread-local COM/MMCSS lifecycle
  - Zero heap allocations and zero mutex locks in active audio loops
  - Per-callback `AudioCallbackInfo` carrying hardware QPC 100-ns timestamps, device positions, and discontinuity/silent flags
- **Lock-Free Buffer Management (`AudioRingBuffer`)**
  - Cache-line separated SPSC interleaved Float32 ring buffer with zero-copy span access and atomic overrun/underrun counters
- **Clock Synchronization, Drift Detection & Latency (`ClockDriftMonitor`, `DuplexClockSynchronizer`)**
  - Hardware-vs-QPC drift estimation in ppm, outlier/discontinuity rejection, and full-duplex Capture/Render clock sync
  - Drives either native `Device::setSampleRate()` (`IAudioClockAdjustment`) or an external resampler
  - Accurate one-way (`Device::getLatencyInfo()`) and full-duplex round-trip (`measureRoundTripLatency()`) latency measurement
- **Hot-Plug & Stream Recovery (`DeviceWatcher`, `StreamRecoveryPlanner`, `Device::reopen` / `switchDevice`)**
  - Thread-safe endpoint notifications with resolved `DeviceType`, `DeviceRole`, and `DeviceState`
  - Deterministic recovery state machine for unplug, default-device switches, mix format changes, and exclusive-mode overrides

## Requirements

- Windows 10 (1703 or later) / Windows 11
- CMake 3.20 or later
- Visual Studio 2022 with the C++ desktop workload and Windows SDK
- Target architectures: `x86`, `x64`, and `arm64`

## Build, Test, and Package

`build.ps1` builds the library, examples, and unit tests, runs CTest, installs
the CMake package, verifies an independent `find_package(wasapi)` consumer,
and builds an architecture-specific ZIP archive. Benchmarks are separate and
disabled by default; pass `-Benchmarks` to include their target in the build.

```powershell
.\build.ps1 -Architecture x86
.\build.ps1 -Architecture x64
.\build.ps1 -Architecture arm64
.\build.ps1 -Configuration Debug -Architecture x64
.\build.ps1 -Architecture x64 -Benchmarks
```

When consumed as a CMake subproject, examples and tests default to `OFF` and
install/CPack rules stay local to standalone builds.

## CMake Integration

```cmake
find_package(wasapi CONFIG REQUIRED)

add_executable(audio_app main.cpp)
target_link_libraries(audio_app PRIVATE wasapi::wasapi)
```

`wasapi/logger_adapter.h` is optional and requires the separate `core_logger`
headers only when explicitly included.

## Quick Start

```cpp
#include <wasapi/device.h>

#include <algorithm>
#include <cstdint>
#include <iostream>

int main() {
    try {
        wasapi::DeviceConfig config;
        config.deviceType   = wasapi::DeviceType::Playback;
        config.sampleRateHz = 48000;
        config.channelCount = 2;
        config.bufferSizeMs = wasapi::toMs(wasapi::LatencyMode::Low);

        auto device = wasapi::Device::create(config);
        device->setCallback([](float* buffer, uint32_t frames, const wasapi::AudioCallbackInfo& info) {
            std::fill_n(buffer, static_cast<size_t>(frames) * info.channelCount, 0.0f);
        });

        device->start();
        const auto latency = device->getLatencyInfo();
        std::cout << "Estimated latency: " << latency.estimatedTotalLatencyMs << " ms\n";
        std::cin.get();
        device->stop();
    } catch (const wasapi::WasapiException& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
```

## Public Headers

| Header | Responsibility |
| --- | --- |
| `<wasapi/types.h>` | Core enums, `AudioStreamFormat`, `FormatNegotiationPolicy`, `NegotiatedFormat`, `LatencyInfo`, `StreamStatistics`, `DeviceConfig` |
| `<wasapi/error.h>` | `ErrorCode`, `WasapiException`, HRESULT mappings |
| `<wasapi/format_negotiation.h>` | `FormatNegotiationEngine` (Shared/Exclusive negotiation & fallback policy) |
| `<wasapi/device.h>` | `Device` (playback/capture/loopback streaming, latency, stats, volume, metering, recovery) |
| `<wasapi/device_enumerator.h>` | `DeviceEnumerator` (endpoint discovery, `DeviceCapabilities`, format probing) |
| `<wasapi/device_watcher.h>` | `DeviceWatcher` (hot-plug, state, and default-device notifications) |
| `<wasapi/audio_ring_buffer.h>` | Lock-free SPSC `AudioRingBuffer` |
| `<wasapi/clock_sync.h>` | `ClockDriftMonitor`, `DuplexClockSynchronizer`, `RoundTripLatency` |
| `<wasapi/stream_recovery.h>` | `StreamRecoveryPlanner`, `StreamRecoveryPolicy`, `DeviceChangeInfo` |
| `<wasapi/logger.h>` | Zero-overhead global log callback |
| `<wasapi/logger_adapter.h>` | Optional `core-logger` integration header |

## Examples

- `examples/enumerate_devices.cpp` — Endpoint enumeration, mix format, and `IAudioClient3` periods
- `examples/playback_simple.cpp` — Sine wave playback with negotiated format and latency diagnostics
- `examples/record_microphone.cpp` — Bounded microphone capture with overrun diagnostics
- `examples/record_loopback.cpp` — System audio loopback capture
- `examples/full_duplex_echo.cpp` — Full-duplex routing with `AudioRingBuffer`, `DuplexClockSynchronizer`, and round-trip latency
- `examples/hot_plug_demo.cpp` — Real-time hot-plug monitoring
- `examples/peak_meter.cpp` — Live ASCII hardware peak meter
- `examples/session_events.cpp` — Live session-disconnect & default-device recovery with `StreamRecoveryPlanner`

## Tests and Benchmarks

- `tests/unit/test_types.cpp` — Public types, channel masks, and WASAPI mode invariants
- `tests/unit/test_format_converter.cpp` — `Int16`, `Int24`, `Int24Packed`, `Int32` conversion accuracy & non-finite safety
- `tests/unit/test_format_negotiation.cpp` — Shared/Exclusive negotiation, fallbacks, auto-convert opt-in/out, strict errors
- `tests/unit/test_audio_ring_buffer.cpp` — Wrap-around, zero-copy spans, XRuns, 1M-frame concurrent SPSC stress test
- `tests/unit/test_clock_sync.cpp` — Single-stream & duplex clock drift, outlier rejection, 10-hour session stability, round-trip latency
- `tests/unit/test_stream_recovery.cpp` — Hot-plug, default-device switch, format-change, and retry backoff state machine
- `benchmarks/bench_audio_infra.cpp` — Reproducible CPU & latency microbenchmarks
- `tests/package-consumer/` — Installed CMake package consumer verification

## License

This project is distributed under the [PolyForm Noncommercial License 1.0.0](LICENSE).
