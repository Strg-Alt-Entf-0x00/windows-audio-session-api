#pragma once
/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Audio Device Enumeration & Endpoint Capability Inspection
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include "error.h"
#include "types.h"
#include <memory>
#include <vector>

namespace wasapi {

/**
 * @brief Discovers Windows audio endpoints and inspects their capabilities.
 *
 * Threading: Construct, use, and destroy each instance on its owning thread
 * because it manages COM interfaces and apartment initialization.
 */
class DeviceEnumerator {
public:
    DeviceEnumerator();
    ~DeviceEnumerator();

    DeviceEnumerator(const DeviceEnumerator&) = delete;
    DeviceEnumerator& operator=(const DeviceEnumerator&) = delete;
    DeviceEnumerator(DeviceEnumerator&&) noexcept;
    DeviceEnumerator& operator=(DeviceEnumerator&&) noexcept;

    /// Enumerate all active endpoints of the given type.
    [[nodiscard]] std::vector<DeviceInfo> enumerateDevices(
        DeviceType type,
        DeviceRole role = DeviceRole::Console);

    /// Retrieve the Windows default endpoint for the given type and role.
    [[nodiscard]] DeviceInfo getDefaultDevice(
        DeviceType type,
        DeviceRole role = DeviceRole::Console);

    /// Retrieve metadata for a specific endpoint ID (must be active).
    [[nodiscard]] DeviceInfo getDeviceById(
        const std::wstring& deviceId,
        DeviceRole role = DeviceRole::Console);

    /// Returns true if the endpoint exists and is currently active.
    [[nodiscard]] bool deviceExists(const std::wstring& deviceId) noexcept;

    /**
     * @brief Query an endpoint's native mix format and engine/hardware period capabilities
     *        without opening a full streaming Device.
     *
     * @param deviceId  Endpoint ID or L"default".
     * @param type      Playback, Capture, or Loopback.
     * @param role      Role used when deviceId == L"default".
     */
    [[nodiscard]] DeviceCapabilities getDeviceCapabilities(
        const std::wstring& deviceId,
        DeviceType type,
        DeviceRole role = DeviceRole::Console);

    /**
     * @brief Probe whether an endpoint directly supports a specific AudioStreamFormat.
     *
     * @param deviceId  Endpoint ID or L"default".
     * @param type      Playback, Capture, or Loopback.
     * @param shareMode Shared or Exclusive.
     * @param format    Stream format to test.
     * @param role      Role used when deviceId == L"default".
     * @return          true if IsFormatSupported returns S_OK.
     */
    [[nodiscard]] bool isFormatSupported(
        const std::wstring& deviceId,
        DeviceType type,
        ShareMode shareMode,
        const AudioStreamFormat& format,
        DeviceRole role = DeviceRole::Console);

private:
    struct Impl;
    std::unique_ptr<Impl> pimpl_;
};

} // namespace wasapi
