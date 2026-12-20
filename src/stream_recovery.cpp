/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Stream Recovery Planner Implementation
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include <wasapi/stream_recovery.h>

#include <algorithm>

namespace wasapi {

StreamRecoveryPlanner::StreamRecoveryPlanner(
    std::wstring configuredDeviceId,
    std::wstring resolvedDeviceId,
    DeviceType deviceType,
    DeviceRole deviceRole,
    StreamRecoveryPolicy policy) noexcept
    : configuredDeviceId_(std::move(configuredDeviceId))
    , resolvedDeviceId_(std::move(resolvedDeviceId))
    , deviceType_(deviceType)
    , deviceRole_(deviceRole)
    , policy_(policy)
{}

void StreamRecoveryPlanner::onStreamRecovered(std::wstring newResolvedDeviceId) noexcept {
    resolvedDeviceId_    = std::move(newResolvedDeviceId);
    consecutiveFailures_ = 0;
}

bool StreamRecoveryPlanner::matchesStreamType(DeviceType incoming) const noexcept {
    if (deviceType_ == DeviceType::Loopback) {
        return incoming == DeviceType::Playback || incoming == DeviceType::Loopback;
    }
    return incoming == deviceType_;
}

uint32_t StreamRecoveryPlanner::computeBackoffMs(uint32_t attemptIndex) const noexcept {
    if (policy_.initialBackoffMs == 0) {
        return 0;
    }
    const uint32_t shift = std::min<uint32_t>(attemptIndex, 10U);
    const uint64_t scaled = static_cast<uint64_t>(policy_.initialBackoffMs) << shift;
    const uint64_t capped = std::min<uint64_t>(scaled, policy_.maxBackoffMs);
    return static_cast<uint32_t>(capped);
}

RecoveryDecision StreamRecoveryPlanner::onSessionEvent(const SessionEventInfo& event) noexcept {
    if (event.event == SessionEvent::VolumeChanged) {
        return {};
    }

    if (event.event == SessionEvent::FormatChanged ||
        event.reason == DisconnectReason::FormatChanged)
    {
        if (!policy_.reopenOnFormatChange) {
            return {};
        }
        return RecoveryDecision{
            RecoveryAction::ReopenSameDevice,
            tracksDefaultEndpoint() ? L"default" : resolvedDeviceId_,
            0,
            consecutiveFailures_ + 1
        };
    }

    if (event.reason == DisconnectReason::ExclusiveModeOverride) {
        if (!policy_.reopenOnExclusiveOverride) {
            return {};
        }
        return RecoveryDecision{
            RecoveryAction::ReopenSameDevice,
            tracksDefaultEndpoint() ? L"default" : resolvedDeviceId_,
            computeBackoffMs(consecutiveFailures_),
            consecutiveFailures_ + 1
        };
    }

    if (event.reason == DisconnectReason::DeviceRemoval ||
        event.event == SessionEvent::DeviceInvalidated ||
        event.event == SessionEvent::Disconnected)
    {
        if (tracksDefaultEndpoint() || policy_.fallbackToDefaultOnRemoval) {
            return RecoveryDecision{
                RecoveryAction::SwitchToDefaultDevice,
                L"default",
                computeBackoffMs(consecutiveFailures_),
                consecutiveFailures_ + 1
            };
        }
        return RecoveryDecision{
            RecoveryAction::ReopenSameDevice,
            resolvedDeviceId_,
            computeBackoffMs(consecutiveFailures_),
            consecutiveFailures_ + 1
        };
    }

    return {};
}

RecoveryDecision StreamRecoveryPlanner::onDeviceChange(const DeviceChangeInfo& change) noexcept {
    switch (change.event) {
        case DeviceEvent::DefaultChanged: {
            if (!tracksDefaultEndpoint() || !policy_.followDefaultDevice) {
                return {};
            }
            if (!matchesStreamType(change.affectedType) || change.affectedRole != deviceRole_) {
                return {};
            }
            if (!change.deviceId.empty() && change.deviceId == resolvedDeviceId_) {
                return {};
            }
            return RecoveryDecision{
                RecoveryAction::SwitchToDefaultDevice,
                L"default",
                0,
                consecutiveFailures_ + 1
            };
        }

        case DeviceEvent::Removed: {
            if (change.deviceId != resolvedDeviceId_) {
                return {};
            }
            if (tracksDefaultEndpoint() || policy_.fallbackToDefaultOnRemoval) {
                return RecoveryDecision{
                    RecoveryAction::SwitchToDefaultDevice,
                    L"default",
                    computeBackoffMs(consecutiveFailures_),
                    consecutiveFailures_ + 1
                };
            }
            return RecoveryDecision{
                RecoveryAction::ReopenSameDevice,
                resolvedDeviceId_,
                computeBackoffMs(consecutiveFailures_),
                consecutiveFailures_ + 1
            };
        }

        case DeviceEvent::StateChanged: {
            if (change.deviceId != resolvedDeviceId_) {
                return {};
            }
            if (change.newState == DeviceState::Active) {
                return {};
            }
            if (tracksDefaultEndpoint() || policy_.fallbackToDefaultOnRemoval) {
                return RecoveryDecision{
                    RecoveryAction::SwitchToDefaultDevice,
                    L"default",
                    computeBackoffMs(consecutiveFailures_),
                    consecutiveFailures_ + 1
                };
            }
            return RecoveryDecision{
                RecoveryAction::ReopenSameDevice,
                resolvedDeviceId_,
                computeBackoffMs(consecutiveFailures_),
                consecutiveFailures_ + 1
            };
        }

        case DeviceEvent::Added: {
            // If we were waiting for a pinned device to return after failure, reopen it.
            if (!tracksDefaultEndpoint() &&
                consecutiveFailures_ > 0 &&
                change.deviceId == configuredDeviceId_)
            {
                return RecoveryDecision{
                    RecoveryAction::ReopenSameDevice,
                    configuredDeviceId_,
                    0,
                    consecutiveFailures_ + 1
                };
            }
            return {};
        }
    }

    return {};
}

RecoveryDecision StreamRecoveryPlanner::onRecoveryFailed(
    RecoveryAction lastAction,
    const std::wstring& targetDeviceId) noexcept
{
    ++consecutiveFailures_;
    if (consecutiveFailures_ >= policy_.maxConsecutiveAttempts) {
        return RecoveryDecision{
            RecoveryAction::GiveUp,
            L"",
            0,
            consecutiveFailures_
        };
    }

    return RecoveryDecision{
        lastAction,
        targetDeviceId,
        computeBackoffMs(consecutiveFailures_ - 1),
        consecutiveFailures_ + 1
    };
}

} // namespace wasapi
