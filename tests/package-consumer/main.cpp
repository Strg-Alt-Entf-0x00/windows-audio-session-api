#include <wasapi/audio_ring_buffer.h>
#include <wasapi/clock_sync.h>
#include <wasapi/format_negotiation.h>
#include <wasapi/logger.h>
#include <wasapi/stream_recovery.h>
#include <wasapi/types.h>

int main() {
    wasapi::setLogCallback({});

    const wasapi::DeviceConfig config;
    if (!config.isValid() ||
        wasapi::getFormatSizeBytes(wasapi::AudioFormat::Float32) != 4 ||
        wasapi::getFormatSizeBytes(wasapi::AudioFormat::Int24Packed) != 3)
    {
        return 1;
    }

    wasapi::AudioRingBuffer ring(64, 2);
    const float samples[4] = {0.25f, -0.25f, 0.5f, -0.5f};
    float out[4]{};
    if (ring.write(samples, 2) != 2 || ring.read(out, 2) != 2) {
        return 1;
    }

    wasapi::ClockDriftMonitor monitor;
    (void)monitor.snapshot();

    wasapi::StreamRecoveryPlanner planner(
        L"default", L"endpoint-1", wasapi::DeviceType::Playback, wasapi::DeviceRole::Console);
    const auto decision = planner.onSessionEvent(
        {wasapi::SessionEvent::FormatChanged, wasapi::DisconnectReason::FormatChanged});
    return decision.action == wasapi::RecoveryAction::ReopenSameDevice ? 0 : 1;
}
