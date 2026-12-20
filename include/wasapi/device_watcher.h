#pragma once
/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Hot-Plug & Audio Endpoint Change Watcher (IMMNotificationClient)
 *
 * Monitors Windows audio endpoints for additions, removals, state changes
 * (active/disabled/unplugged), and default-device changes across roles.
 *
 * Thread-Safety:
 *   Construct, start, stop, and destroy on one application-owned thread.
 *   DeviceChangeCallback is invoked on a Windows COM notification thread:
 *   it must be thread-safe, non-blocking, and must not call back into
 *   wasapi synchronously.
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include "error.h"
#include "stream_recovery.h"
#include "types.h"
#include <functional>
#include <memory>

namespace wasapi {

/// Callback signature for endpoint change notifications.
using DeviceChangeCallback = std::function<void(const DeviceChangeInfo& info)>;

/**
 * @brief RAII audio endpoint watcher backed by IMMNotificationClient.
 */
class DeviceWatcher {
public:
    explicit DeviceWatcher(DeviceChangeCallback callback);
    ~DeviceWatcher();

    DeviceWatcher(const DeviceWatcher&) = delete;
    DeviceWatcher& operator=(const DeviceWatcher&) = delete;
    DeviceWatcher(DeviceWatcher&&) noexcept;
    DeviceWatcher& operator=(DeviceWatcher&&) noexcept;

    /// Stop delivering callbacks (safe to call multiple times).
    void stop() noexcept;

    /// Resume delivering callbacks after stop().
    void start();

    /// Returns true while endpoint monitoring is active.
    [[nodiscard]] bool isWatching() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> pimpl_;
};

} // namespace wasapi
