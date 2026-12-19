# WASAPI

[![Version](https://img.shields.io/badge/version-0.9.2-blue.svg)](https://github.com/Strg-Alt-Entf-0x00/windows-audio-session-api)
[![License](https://img.shields.io/badge/license-PolyForm%20Noncommercial-blue.svg)](LICENSE)
[![CI](https://github.com/Strg-Alt-Entf-0x00/windows-audio-session-api/actions/workflows/ci.yml/badge.svg)](https://github.com/Strg-Alt-Entf-0x00/windows-audio-session-api/actions/workflows/ci.yml)
[![C++](https://img.shields.io/badge/C++-20-orange.svg)](https://isocpp.org/)

WASAPI is a Windows-only C++20 library for audio playback, capture, and
loopback capture. It provides audio-device enumeration, endpoint notifications,
format negotiation and conversion, stream callbacks, volume controls, session
events, and audio-position queries.

## Requirements

- Windows 10 version 1607 or later
- CMake 3.20 or later
- Visual Studio 2022 with the C++ desktop workload and Windows SDK
- Target architectures: x86, x64, and ARM64

## Build, test, and package

`build.ps1` builds the library and examples, runs the available tests, installs
the CMake package, verifies it with a separate consumer project, and creates a
ZIP package. If `-Architecture` is omitted, the script targets the host
architecture.

```powershell
.\build.ps1 -Architecture x86
.\build.ps1 -Architecture x64
.\build.ps1 -Architecture arm64
.\build.ps1 -Configuration Debug -Architecture arm64
```

Unit tests cover
format conversion and public type validation; a separate test builds and runs
a consumer against the installed package. CI builds all three architectures.
On x64 CI runners, ARM64 binaries are cross-compiled and packaged but cannot
be run there.

When WASAPI is added as a CMake subproject, examples and tests are disabled by
default and the parent project does not inherit WASAPI install or CPack rules.
The `WASAPI_BUILD_EXAMPLES` and `WASAPI_BUILD_TESTS` options can explicitly
enable its development targets.

## CMake integration

After installing a build, consume it with the exported CMake target:

```cmake
find_package(wasapi CONFIG REQUIRED)

add_executable(audio_app main.cpp)
target_link_libraries(audio_app PRIVATE wasapi::wasapi)
```

The package provides the public headers, static library, CMake target, and
documentation. `wasapi/logger_adapter.h` is optional and requires the separate
`core_logger` headers when included.

## Basic playback

```cpp
#include <wasapi/device.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>

int main() {
    try {
        wasapi::DeviceConfig config;
        config.deviceType = wasapi::DeviceType::Playback;
        config.sampleRateHz = 48000;
        config.channelCount = 2;

        auto device = wasapi::Device::create(config);
        device->setCallback([channels = config.channelCount](
                                float* buffer, uint32_t frames) {
            std::fill_n(buffer, static_cast<std::size_t>(frames) * channels, 0.0f);
        });

        if (!device->start()) {
            return 1;
        }
        std::cin.get();
        device->stop();
    } catch (const wasapi::WasapiException& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
```

Audio callbacks receive interleaved Float32 samples. `frameCount` is the number
of frames, so the sample count is `frameCount * channelCount`. The callback
runs on the real-time audio thread: avoid allocations, blocking, I/O, and
exceptions. See `examples/playback_simple.cpp` for a complete playback
example.

## API overview

- `Device` opens and controls playback, capture, or loopback streams.
- `DeviceEnumerator` lists endpoints and retrieves default devices.
- `DeviceWatcher` reports endpoint additions, removals, and default-device
  changes.
- `DeviceConfig` selects the endpoint, stream type, sharing mode, format,
  sample rate, channels, and requested buffer duration.
- `Device::negotiatedAudioFormat()` reports the stream format selected by the
  endpoint negotiation. Callbacks use Float32 samples.
- Create, use, and destroy COM-backed objects on their owning application
  thread.
- Session callbacks run on a COM notification thread. Keep them thread-safe
  and short; dispatch work that may block to an application-owned thread.

The requested buffer duration is a target. Windows and the endpoint determine
the actual stream configuration and latency.

## Examples

The standalone examples are kept directly in `examples/`:

- `enumerate_devices.cpp` lists playback and capture endpoints.
- `playback_simple.cpp` generates a playback signal.
- `record_microphone.cpp` captures microphone input into a bounded in-memory
  buffer.
- `record_loopback.cpp` captures system audio into a bounded in-memory buffer.
- `full_duplex_echo.cpp` routes microphone input to playback with a
  single-producer/single-consumer ring buffer.
- `hot_plug_demo.cpp` monitors endpoint changes.
- `peak_meter.cpp` displays endpoint peak levels.
- `session_events.cpp` monitors audio-session notifications.

Examples compile as part of the build but are not run automatically because
most require audio devices and user interaction. They are demonstrations, not
hardware-independent integration tests.

## Tests

Tests live under `tests/`. `tests/unit/` contains format-conversion and public
type-validation tests; `tests/package-consumer/` validates the installed CMake
package independently of the source tree. No physical audio device is
required to run these tests.

## License

This project is distributed under the
[PolyForm Noncommercial License 1.0.0](LICENSE).
