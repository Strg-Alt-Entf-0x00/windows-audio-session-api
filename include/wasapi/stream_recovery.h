#pragma once
/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Deterministic Stream Recovery Policy & Planner
 *
 * Evaluates DeviceWatcher hot-plug events and SessionEvent notifications to
 * decide the exact recovery action (reset, reopen same endpoint, or switch
 * to the new default endpoint) with bounded retries and exponential backoff.
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include "types.h"
#include <cstdint>
#include <string>

namespace wasapi {

/**
 * @brief Device hot-plug event types (shared between DeviceWatcher and recovery planner).
 */
enum class DeviceEvent {
    Added,          ///< A new audio endpoint was connected
    Removed,        ///< An audio endpoint was disconnected
    DefaultChanged, ///< The Windows default audio device changed
    StateChanged    ///< An endpoint's state changed (active/disabled/unplugged)
};

/**
 * @brief Information about a device change event.
 */
struct DeviceChangeInfo {
    std::wstring deviceId;
    DeviceEvent  event        = DeviceEvent::StateChanged;
    DeviceType   affectedType = DeviceType::Playback;
    DeviceRole   affectedRole = DeviceRole::Console;
    DeviceState  newState     = DeviceState::Active;
    bool         isDefault    = false;
};

/**
 * @brief Action recommended by StreamRecoveryPlanner.
 */
enum class RecoveryAction {
    None,                  ///< Event does not affect this stream
    ResetStream,           ///< Fast stream reset (Stop -> Reset -> Start)
    ReopenSameDevice,      ///< Re-negotiate format and reopen the same endpoint
    SwitchToDefaultDevice, ///< Reopen using the current Windows default endpoint
    GiveUp                 ///< Retry budget exhausted; application intervention required
};

/**
 * @brief Configuration for automatic/assisted stream recovery.
 */
struct StreamRecoveryPolicy {
    bool     followDefaultDevice      = true;  ///< Switch endpoints when default changes (for L"default" streams)
    bool     fallbackToDefaultOnRemoval = true; ///< Fall back to default endpoint if pinned device is removed
    bool     reopenOnFormatChange     = true;  ///< Reopen and renegotiate when Windows mix format changes
    bool     reopenOnExclusiveOverride = true; ///< Retry reopening after exclusive-mode takeover
    uint32_t maxConsecutiveAttempts   = 5;
    uint32_t initialBackoffMs         = 100;
    uint32_t maxBackoffMs             = 2000;
};

struct RecoveryDecision {
    RecoveryAction action        = RecoveryAction::None;
    std::wstring   targetDeviceId;
    uint32_t       delayMs       = 0;
    uint32_t       attemptNumber = 0;
};

/**
 * @brief Pure state machine that plans recovery actions for an active audio stream.
 *
 * Decoupled from COM so hot-plug and session disconnect recovery flows can be
 * exhaustively unit-tested without physical audio hardware.
 */
class StreamRecoveryPlanner {
public:
    StreamRecoveryPlanner(
        std::wstring configuredDeviceId,
        std::wstring resolvedDeviceId,
        DeviceType deviceType,
        DeviceRole deviceRole,
        StreamRecoveryPolicy policy = {}) noexcept;

    /// Update the resolved endpoint ID after a successful open/reopen/switch.
    void onStreamRecovered(std::wstring newResolvedDeviceId) noexcept;

    /// Evaluate a Windows session lifecycle event (from Device::setSessionEventCallback).
    [[nodiscard]] RecoveryDecision onSessionEvent(const SessionEventInfo& event) noexcept;

    /// Evaluate a Windows device notification event (from DeviceWatcher).
    [[nodiscard]] RecoveryDecision onDeviceChange(const DeviceChangeInfo& change) noexcept;

    /// Record a failed recovery attempt and obtain the next retry backoff decision.
    [[nodiscard]] RecoveryDecision onRecoveryFailed(RecoveryAction lastAction,
                                                    const std::wstring& targetDeviceId) noexcept;

    [[nodiscard]] uint32_t consecutiveFailures() const noexcept { return consecutiveFailures_; }
    [[nodiscard]] const std::wstring& resolvedDeviceId() const noexcept { return resolvedDeviceId_; }
    [[nodiscard]] bool tracksDefaultEndpoint() const noexcept { return configuredDeviceId_ == L"default"; }

private:
    [[nodiscard]] uint32_t computeBackoffMs(uint32_t attemptIndex) const noexcept;
    [[nodiscard]] bool matchesStreamType(DeviceType incoming) const noexcept;

    std::wstring         configuredDeviceId_;
    std::wstring         resolvedDeviceId_;
    DeviceType           deviceType_;
    DeviceRole           deviceRole_;
    StreamRecoveryPolicy policy_;
    uint32_t             consecutiveFailures_ = 0;
};

} // namespace wasapi
