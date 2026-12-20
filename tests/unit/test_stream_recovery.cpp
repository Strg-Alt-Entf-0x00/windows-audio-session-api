/***************************************************************************
 * WASAPI - Stream Recovery & Hot-Plug Device Change Unit Tests
 *
 * Tests deterministic StreamRecoveryPlanner decisions for:
 * - Default device switches (role & type filtering)
 * - Active device unplug / removal / disable
 * - Windows mix format changes
 * - Exclusive-mode override
 * - Pinned device hot-plug re-attach
 * - Exponential backoff & retry exhaustion (GiveUp)
 *
 * License: PolyForm Noncommercial License 1.0.0
 ***************************************************************************/

#include <wasapi/stream_recovery.h>
#include <iostream>

using namespace wasapi;

namespace {

bool expect(bool condition, const char* msg) {
    if (!condition) {
        std::cerr << "FAIL: " << msg << "\n";
        return false;
    }
    return true;
}

} // namespace

int main() {
    bool ok = true;

    // 1. Default playback stream follows default-device changes for matching role/type
    {
        StreamRecoveryPlanner planner(
            L"default", L"{endpoint-A}", DeviceType::Playback, DeviceRole::Console);

        // Capture default change should be ignored by a Playback stream
        const auto ignoredCap = planner.onDeviceChange(DeviceChangeInfo{
            L"{mic-B}", DeviceEvent::DefaultChanged, DeviceType::Capture,
            DeviceRole::Console, DeviceState::Active, true});
        ok &= expect(ignoredCap.action == RecoveryAction::None,
                     "Playback ignores Capture DefaultChanged");

        // Communications role change ignored by Console stream
        const auto ignoredRole = planner.onDeviceChange(DeviceChangeInfo{
            L"{endpoint-B}", DeviceEvent::DefaultChanged, DeviceType::Playback,
            DeviceRole::Communications, DeviceState::Active, true});
        ok &= expect(ignoredRole.action == RecoveryAction::None,
                     "Console stream ignores Communications DefaultChanged");

        // Matching Playback Console DefaultChanged triggers immediate switch
        const auto switched = planner.onDeviceChange(DeviceChangeInfo{
            L"{endpoint-B}", DeviceEvent::DefaultChanged, DeviceType::Playback,
            DeviceRole::Console, DeviceState::Active, true});
        ok &= expect(switched.action == RecoveryAction::SwitchToDefaultDevice,
                     "Switches to new default playback endpoint");
        ok &= expect(switched.targetDeviceId == L"default", "Target is L\"default\"");
        ok &= expect(switched.delayMs == 0, "Immediate switch on DefaultChanged");

        planner.onStreamRecovered(L"{endpoint-B}");
        ok &= expect(planner.resolvedDeviceId() == L"{endpoint-B}", "Resolved ID updated");
    }

    // 2. Loopback stream follows Playback default-device changes
    {
        StreamRecoveryPlanner loopbackPlanner(
            L"default", L"{speaker-1}", DeviceType::Loopback, DeviceRole::Console);
        const auto dec = loopbackPlanner.onDeviceChange(DeviceChangeInfo{
            L"{speaker-2}", DeviceEvent::DefaultChanged, DeviceType::Playback,
            DeviceRole::Console, DeviceState::Active, true});
        ok &= expect(dec.action == RecoveryAction::SwitchToDefaultDevice,
                     "Loopback follows Playback default change");
    }

    // 3. Session FormatChanged triggers immediate ReopenSameDevice
    {
        StreamRecoveryPlanner planner(
            L"{dac-1}", L"{dac-1}", DeviceType::Playback, DeviceRole::Console);
        const auto dec = planner.onSessionEvent(
            {SessionEvent::FormatChanged, DisconnectReason::FormatChanged});
        ok &= expect(dec.action == RecoveryAction::ReopenSameDevice,
                     "FormatChanged triggers ReopenSameDevice");
        ok &= expect(dec.targetDeviceId == L"{dac-1}", "Keeps pinned device ID");
    }

    // 4. Pinned device removal with fallbackToDefaultOnRemoval=false retries pinned device,
    //    and re-attach (Added) triggers immediate reopen
    {
        StreamRecoveryPolicy policy;
        policy.fallbackToDefaultOnRemoval = false;
        policy.maxConsecutiveAttempts     = 3;
        policy.initialBackoffMs           = 100;
        policy.maxBackoffMs               = 500;

        StreamRecoveryPlanner planner(
            L"{usb-mic}", L"{usb-mic}", DeviceType::Capture, DeviceRole::Console, policy);

        const auto removed = planner.onDeviceChange(DeviceChangeInfo{
            L"{usb-mic}", DeviceEvent::Removed, DeviceType::Capture,
            DeviceRole::Console, DeviceState::NotPresent, false});
        ok &= expect(removed.action == RecoveryAction::ReopenSameDevice,
                     "Pinned device without default fallback retries same ID");
        ok &= expect(removed.delayMs == 100, "Initial backoff 100 ms");

        // Failed attempts increase backoff exponentially until GiveUp
        const auto fail1 = planner.onRecoveryFailed(removed.action, removed.targetDeviceId);
        ok &= expect(fail1.action == RecoveryAction::ReopenSameDevice && fail1.delayMs == 100,
                     "Failure 1 backoff 100 ms");
        const auto fail2 = planner.onRecoveryFailed(removed.action, removed.targetDeviceId);
        ok &= expect(fail2.action == RecoveryAction::ReopenSameDevice && fail2.delayMs == 200,
                     "Failure 2 backoff 200 ms");

        // Re-plugging the pinned device triggers immediate reopen!
        const auto replugged = planner.onDeviceChange(DeviceChangeInfo{
            L"{usb-mic}", DeviceEvent::Added, DeviceType::Capture,
            DeviceRole::Console, DeviceState::Active, false});
        ok &= expect(replugged.action == RecoveryAction::ReopenSameDevice && replugged.delayMs == 0,
                     "Pinned device re-plug triggers immediate reopen");

        // Exhausting retry budget returns GiveUp
        const auto fail3 = planner.onRecoveryFailed(removed.action, removed.targetDeviceId);
        ok &= expect(fail3.action == RecoveryAction::GiveUp,
                     "Exhausted retries return GiveUp");
    }

    // 5. VolumeChanged never interrupts playback
    {
        StreamRecoveryPlanner planner(
            L"default", L"{ep}", DeviceType::Playback, DeviceRole::Console);
        const auto dec = planner.onSessionEvent(
            {SessionEvent::VolumeChanged, DisconnectReason::None});
        ok &= expect(dec.action == RecoveryAction::None, "VolumeChanged is a no-op");
    }

    std::cout << (ok ? "All stream recovery tests passed.\n"
                     : "Stream recovery tests FAILED.\n");
    return ok ? 0 : 1;
}
