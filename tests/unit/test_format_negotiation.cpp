/***************************************************************************
 * WASAPI - Format Negotiation Unit Tests
 *
 * Exhaustively tests Shared vs. Exclusive format negotiation, fallback
 * priority lists, channel masks, closestMatch, Windows AUTOCONVERTPCM
 * opt-in/opt-out, unsupported formats, and zero-silent-change guarantees.
 *
 * License: PolyForm Noncommercial License 1.0.0
 ***************************************************************************/

#include <wasapi/format_negotiation.h>
#include <algorithm>
#include <iostream>
#include <vector>

using namespace wasapi;

namespace {

bool expect(bool condition, const char* msg) {
    if (!condition) {
        std::cerr << "FAIL: " << msg << "\n";
        return false;
    }
    return true;
}

FormatProbeFn makeEndpointProbe(
    std::vector<AudioStreamFormat> supportedFormats,
    std::optional<AudioStreamFormat> sharedClosest = std::nullopt)
{
    return [supported = std::move(supportedFormats),
            closest = sharedClosest](const AudioStreamFormat& candidate,
                                     ShareMode mode) -> FormatProbeResult {
        if (std::find(supported.begin(), supported.end(), candidate) != supported.end()) {
            return {FormatSupportStatus::Supported, std::nullopt};
        }
        if (mode == ShareMode::Shared && closest) {
            return {FormatSupportStatus::SupportedWithClosest, closest};
        }
        return {FormatSupportStatus::Unsupported, std::nullopt};
    };
}

} // namespace

int main() {
    bool ok = true;

    const AudioStreamFormat mix48StereoFloat{48000, 2, AudioFormat::Float32, ChannelMask::Stereo};

    // 1. Exact Shared Mode match (no auto-convert needed)
    {
        auto probe = makeEndpointProbe({mix48StereoFloat});
        const auto res = FormatNegotiationEngine::negotiate(
            mix48StereoFloat, ShareMode::Shared, FormatNegotiationPolicy{}, mix48StereoFloat, probe);
        ok &= expect(res.exactMatch, "Shared exact match flag");
        ok &= expect(res.matchKind == FormatMatchKind::Exact, "Shared exact matchKind");
        ok &= expect(!res.usesWindowsAutoConvert, "No Windows auto-convert on exact match");
        ok &= expect(!res.usesSampleFormatConversion, "No PCM conversion for Float32");
        ok &= expect(!res.sampleRateChanged && !res.channelCountChanged && !res.sampleFormatChanged,
                     "No change flags set on exact match");
    }

    // 2. Shared Mode with AUTOCONVERTPCM enabled (e.g. 16 kHz Mono for ASR on 48 kHz Stereo mix)
    {
        const AudioStreamFormat req16Mono{16000, 1, AudioFormat::Float32, ChannelMask::Mono};
        auto probe = makeEndpointProbe({mix48StereoFloat}, mix48StereoFloat);
        FormatNegotiationPolicy policy;
        policy.allowSharedAutoConvert = true;

        const auto res = FormatNegotiationEngine::negotiate(
            req16Mono, ShareMode::Shared, policy, mix48StereoFloat, probe);
        ok &= expect(res.matchKind == FormatMatchKind::WindowsAutoConvert,
                     "Shared auto-convert selected");
        ok &= expect(res.usesWindowsAutoConvert, "usesWindowsAutoConvert explicitly reported");
        ok &= expect(res.stream == req16Mono, "Client stream keeps requested 16kHz mono");
        ok &= expect(res.mixFormat == mix48StereoFloat, "Mix format transparently reported");
    }

    // 3. Shared Mode with AUTOCONVERTPCM disabled (external resampler in audio-dsp owns SRC!)
    {
        const AudioStreamFormat req441{44100, 2, AudioFormat::Float32, ChannelMask::Stereo};
        auto probe = makeEndpointProbe({mix48StereoFloat}, mix48StereoFloat);
        FormatNegotiationPolicy policy = FormatNegotiationPolicy::flexible(false);

        const auto res = FormatNegotiationEngine::negotiate(
            req441, ShareMode::Shared, policy, mix48StereoFloat, probe);
        ok &= expect(!res.usesWindowsAutoConvert, "AUTOCONVERTPCM disabled when opted out");
        ok &= expect(res.matchKind == FormatMatchKind::ClosestMatch, "Uses closestMatch");
        ok &= expect(res.stream.sampleRateHz == 48000, "Selected 48kHz mix rate");
        ok &= expect(res.sampleRateChanged, "sampleRateChanged explicitly flagged");
        ok &= expect(!res.exactMatch, "exactMatch is false");
    }

    // 4. Shared Mode strict policy rejects closestMatch when rate differs
    {
        const AudioStreamFormat req441{44100, 2, AudioFormat::Float32, ChannelMask::Stereo};
        auto probe = makeEndpointProbe({mix48StereoFloat}, mix48StereoFloat);
        FormatNegotiationPolicy strictPolicy = FormatNegotiationPolicy::strict(false);

        bool threwInvalidFormat = false;
        try {
            (void)FormatNegotiationEngine::negotiate(
                req441, ShareMode::Shared, strictPolicy, mix48StereoFloat, probe);
        } catch (const WasapiException& ex) {
            threwInvalidFormat = (ex.code() == ErrorCode::InvalidFormat);
        }
        ok &= expect(threwInvalidFormat, "Strict Shared policy throws InvalidFormat");
    }

    // 5. Exclusive Mode: hardware only supports Int24Packed (S24_3LE) at 48 kHz Stereo
    {
        const AudioStreamFormat reqFloat{48000, 2, AudioFormat::Float32, ChannelMask::Stereo};
        const AudioStreamFormat hwInt24Packed{48000, 2, AudioFormat::Int24Packed, ChannelMask::Stereo};
        auto probe = makeEndpointProbe({hwInt24Packed});
        FormatNegotiationPolicy policy;
        policy.allowSampleFormatFallback = true;
        policy.allowSampleRateFallback   = false;
        policy.allowChannelCountFallback = false;

        const auto res = FormatNegotiationEngine::negotiate(
            reqFloat, ShareMode::Exclusive, policy, mix48StereoFloat, probe);
        ok &= expect(!res.usesWindowsAutoConvert, "Exclusive never uses Windows auto-convert");
        ok &= expect(res.stream == hwInt24Packed, "Exclusive selected Int24Packed fallback");
        ok &= expect(res.sampleFormatChanged, "sampleFormatChanged explicitly flagged");
        ok &= expect(res.usesSampleFormatConversion, "Int24Packed triggers Float32<->PCM converter");
        ok &= expect(!res.sampleRateChanged && !res.channelCountChanged,
                     "Rate and channels preserved");
    }

    // 6. Exclusive Mode: explicit application preferredStreamFormats priority respected
    {
        const AudioStreamFormat req96{96000, 2, AudioFormat::Float32, ChannelMask::Stereo};
        const AudioStreamFormat pref1{96000, 2, AudioFormat::Int24, ChannelMask::Stereo};
        const AudioStreamFormat pref2{48000, 2, AudioFormat::Int32, ChannelMask::Stereo};
        auto probe = makeEndpointProbe({pref2, {48000, 2, AudioFormat::Int16, ChannelMask::Stereo}});

        FormatNegotiationPolicy policy;
        policy.preferredStreamFormats = {pref1, pref2};

        const auto res = FormatNegotiationEngine::negotiate(
            req96, ShareMode::Exclusive, policy, mix48StereoFloat, probe);
        ok &= expect(res.stream == pref2, "Second explicit preference selected in order");
        ok &= expect(res.sampleRateChanged && res.sampleFormatChanged,
                     "Both rate and format changes explicitly reported");
    }

    // 7. Exclusive Mode: channel mask adaptation (5.1 surround fallback)
    {
        const uint32_t alt6ChMask =
            ChannelMask::FrontLeft | ChannelMask::FrontRight | ChannelMask::FrontCenter |
            ChannelMask::LowFrequency | ChannelMask::SideLeft | ChannelMask::SideRight;
        const AudioStreamFormat req51{48000, 6, AudioFormat::Int24, alt6ChMask};
        const AudioStreamFormat hw51{48000, 6, AudioFormat::Int24, ChannelMask::Surround51};
        auto probe = makeEndpointProbe({hw51});

        FormatNegotiationPolicy policy;
        policy.allowChannelMaskFallback = true;
        const auto res = FormatNegotiationEngine::negotiate(
            req51, ShareMode::Exclusive, policy, hw51, probe);
        ok &= expect(res.stream == hw51, "Adapted to endpoint 5.1 channel mask");
        ok &= expect(res.channelMaskChanged, "channelMaskChanged explicitly reported");
        ok &= expect(!res.channelCountChanged, "Channel count preserved");
    }

    // 8. Exclusive Mode: completely unsupported format throws InvalidFormat cleanly
    {
        const AudioStreamFormat req192{192000, 8, AudioFormat::Float32, ChannelMask::Surround71};
        auto probe = makeEndpointProbe({{48000, 2, AudioFormat::Int16, ChannelMask::Stereo}});
        FormatNegotiationPolicy policy = FormatNegotiationPolicy::strict(false);

        bool threwInvalidFormat = false;
        try {
            (void)FormatNegotiationEngine::negotiate(
                req192, ShareMode::Exclusive, policy, mix48StereoFloat, probe);
        } catch (const WasapiException& ex) {
            threwInvalidFormat = (ex.code() == ErrorCode::InvalidFormat);
        }
        ok &= expect(threwInvalidFormat, "Unsupported Exclusive format throws InvalidFormat");
    }

    // 9. Exclusive Mode: fallback to sample rate + channel count when permitted
    {
        const AudioStreamFormat req96Mono{96000, 1, AudioFormat::Float32, ChannelMask::Mono};
        const AudioStreamFormat hw48StereoInt16{48000, 2, AudioFormat::Int16, ChannelMask::Stereo};
        auto probe = makeEndpointProbe({hw48StereoInt16});
        FormatNegotiationPolicy policy = FormatNegotiationPolicy::flexible(false);

        const auto res = FormatNegotiationEngine::negotiate(
            req96Mono, ShareMode::Exclusive, policy, mix48StereoFloat, probe);
        ok &= expect(res.stream == hw48StereoInt16, "Flexible Exclusive fell back to 48kHz stereo Int16");
        ok &= expect(res.sampleRateChanged && res.channelCountChanged && res.sampleFormatChanged,
                     "All three change flags explicitly set");
    }

    std::cout << (ok ? "All format negotiation tests passed.\n"
                     : "Format negotiation tests FAILED.\n");
    return ok ? 0 : 1;
}
