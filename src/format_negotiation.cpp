/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Platform-Independent Audio Format Negotiation Engine Implementation
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include <wasapi/format_negotiation.h>

#include <algorithm>
#include <array>
#include <sstream>
#include <vector>

namespace wasapi {

namespace {

constexpr std::array<uint32_t, 8> kStandardSampleRates = {
    48000, 44100, 96000, 88200, 192000, 32000, 24000, 16000
};

void appendUniqueFormat(std::vector<AudioStreamFormat>& list,
                        const AudioStreamFormat& candidate) {
    if (!candidate.isValid()) {
        return;
    }
    if (std::find(list.begin(), list.end(), candidate) == list.end()) {
        list.push_back(candidate);
    }
}

AudioStreamFormat normalizeFormat(AudioStreamFormat fmt) noexcept {
    fmt.channelMask = fmt.effectiveChannelMask();
    return fmt;
}

std::vector<AudioFormat> buildFormatPriorityList(const AudioStreamFormat& requested,
                                                 const FormatNegotiationPolicy& policy) {
    std::vector<AudioFormat> formats;
    formats.push_back(requested.format);
    if (!policy.allowSampleFormatFallback) {
        return formats;
    }
    for (AudioFormat fmt : policy.preferredFormats) {
        if (isValidAudioFormat(fmt) &&
            std::find(formats.begin(), formats.end(), fmt) == formats.end()) {
            formats.push_back(fmt);
        }
    }
    return formats;
}

std::vector<uint32_t> buildSampleRatePriorityList(const AudioStreamFormat& requested,
                                                  const FormatNegotiationPolicy& policy,
                                                  const std::optional<AudioStreamFormat>& mixFormat) {
    std::vector<uint32_t> rates;
    rates.push_back(requested.sampleRateHz);
    if (!policy.allowSampleRateFallback) {
        return rates;
    }

    auto pushUnique = [&](uint32_t rate) {
        if (rate >= kMinSampleRateHz && rate <= kMaxSampleRateHz &&
            std::find(rates.begin(), rates.end(), rate) == rates.end()) {
            rates.push_back(rate);
        }
    };

    if (!policy.preferredSampleRates.empty()) {
        for (uint32_t rate : policy.preferredSampleRates) {
            pushUnique(rate);
        }
    } else {
        if (mixFormat && mixFormat->isValid()) {
            pushUnique(mixFormat->sampleRateHz);
        }
        for (uint32_t rate : kStandardSampleRates) {
            pushUnique(rate);
        }
    }
    return rates;
}

std::vector<std::pair<uint16_t, uint32_t>> buildChannelLayouts(
    const AudioStreamFormat& requested,
    const FormatNegotiationPolicy& policy,
    const std::optional<AudioStreamFormat>& mixFormat)
{
    std::vector<std::pair<uint16_t, uint32_t>> layouts;
    auto pushUnique = [&](uint16_t ch, uint32_t mask) {
        if (ch < kMinChannelCount || ch > kMaxChannelCount) {
            return;
        }
        const uint32_t resolvedMask = (mask != 0U) ? mask : defaultChannelMask(ch);
        if (std::popcount(resolvedMask) != ch) {
            return;
        }
        const std::pair<uint16_t, uint32_t> entry{ch, resolvedMask};
        if (std::find(layouts.begin(), layouts.end(), entry) == layouts.end()) {
            layouts.push_back(entry);
        }
    };

    pushUnique(requested.channelCount, requested.effectiveChannelMask());

    if (policy.allowChannelMaskFallback) {
        pushUnique(requested.channelCount, defaultChannelMask(requested.channelCount));
        if (mixFormat && mixFormat->isValid() &&
            mixFormat->channelCount == requested.channelCount) {
            pushUnique(mixFormat->channelCount, mixFormat->effectiveChannelMask());
        }
    }

    if (policy.allowChannelCountFallback) {
        if (mixFormat && mixFormat->isValid()) {
            pushUnique(mixFormat->channelCount, mixFormat->effectiveChannelMask());
        }
        pushUnique(2, ChannelMask::Stereo);
        pushUnique(1, ChannelMask::Mono);
    }

    return layouts;
}

} // namespace

bool FormatNegotiationEngine::isCandidateAllowedByPolicy(
    const AudioStreamFormat& requested,
    const AudioStreamFormat& candidate,
    const FormatNegotiationPolicy& policy) noexcept
{
    if (!requested.isValid() || !candidate.isValid()) {
        return false;
    }
    if (candidate.sampleRateHz != requested.sampleRateHz && !policy.allowSampleRateFallback) {
        return false;
    }
    if (candidate.channelCount != requested.channelCount && !policy.allowChannelCountFallback) {
        return false;
    }
    if (candidate.channelCount == requested.channelCount &&
        candidate.effectiveChannelMask() != requested.effectiveChannelMask() &&
        !policy.allowChannelMaskFallback) {
        return false;
    }
    if (candidate.format != requested.format && !policy.allowSampleFormatFallback) {
        return false;
    }
    return true;
}

NegotiatedFormat FormatNegotiationEngine::buildResult(
    const AudioStreamFormat& requested,
    const AudioStreamFormat& selected,
    const std::optional<AudioStreamFormat>& mixFormat,
    ShareMode shareMode,
    FormatMatchKind matchKind,
    bool usesWindowsAutoConvert) noexcept
{
    const AudioStreamFormat normReq = normalizeFormat(requested);
    const AudioStreamFormat normSel = normalizeFormat(selected);

    NegotiatedFormat result;
    result.requested                  = normReq;
    result.stream                     = normSel;
    result.mixFormat                  = (mixFormat && mixFormat->isValid())
                                            ? normalizeFormat(*mixFormat)
                                            : normSel;
    result.shareMode                  = shareMode;
    result.matchKind                  = matchKind;
    result.exactMatch                 = (normSel == normReq);
    result.usesWindowsAutoConvert     = usesWindowsAutoConvert;
    result.usesSampleFormatConversion = (normSel.format != AudioFormat::Float32);
    result.sampleRateChanged          = (normSel.sampleRateHz != normReq.sampleRateHz);
    result.channelCountChanged        = (normSel.channelCount != normReq.channelCount);
    result.channelMaskChanged         = (normSel.effectiveChannelMask() != normReq.effectiveChannelMask());
    result.sampleFormatChanged        = (normSel.format != normReq.format);
    return result;
}

NegotiatedFormat FormatNegotiationEngine::negotiate(
    const AudioStreamFormat& requestedRaw,
    ShareMode shareMode,
    const FormatNegotiationPolicy& policy,
    const std::optional<AudioStreamFormat>& mixFormat,
    const FormatProbeFn& probe)
{
    if (!requestedRaw.isValid() || !policy.isValid() || !probe) {
        throw WasapiException(ErrorCode::InvalidParameter,
            "Invalid format negotiation parameters");
    }

    const AudioStreamFormat requested = normalizeFormat(requestedRaw);

    // 1. Probe primary requested format directly on the endpoint.
    const FormatProbeResult primaryProbe = probe(requested, shareMode);
    if (primaryProbe.status == FormatSupportStatus::Supported) {
        return buildResult(requested, requested, mixFormat, shareMode,
                           FormatMatchKind::Exact, false);
    }

    // 2. Shared Mode: if Windows automatic PCM conversion (AUTOCONVERTPCM) is
    //    explicitly permitted by policy, the shared audio engine converts our
    //    exact client format into the endpoint mix format without altering the
    //    client's sample rate, channels, or format.
    if (shareMode == ShareMode::Shared && policy.allowSharedAutoConvert) {
        return buildResult(requested, requested, mixFormat, shareMode,
                           FormatMatchKind::WindowsAutoConvert, true);
    }

    // 3. Evaluate explicit application-supplied preferred stream formats in priority order.
    for (const AudioStreamFormat& prefRaw : policy.preferredStreamFormats) {
        const AudioStreamFormat pref = normalizeFormat(prefRaw);
        if (pref == requested) {
            continue;
        }
        const FormatProbeResult prefProbe = probe(pref, shareMode);
        if (prefProbe.status == FormatSupportStatus::Supported) {
            return buildResult(requested, pref, mixFormat, shareMode,
                               FormatMatchKind::PreferredFallback, false);
        }
    }

    // 4. Shared Mode closest match reported by IsFormatSupported (if policy allows it).
    if (shareMode == ShareMode::Shared &&
        policy.useClosestMatch &&
        primaryProbe.status == FormatSupportStatus::SupportedWithClosest &&
        primaryProbe.closestMatch &&
        primaryProbe.closestMatch->isValid())
    {
        const AudioStreamFormat closest = normalizeFormat(*primaryProbe.closestMatch);
        if (isCandidateAllowedByPolicy(requested, closest, policy)) {
            return buildResult(requested, closest, mixFormat, shareMode,
                               FormatMatchKind::ClosestMatch, false);
        }
    }

    // 5. Structured fallback search respecting policy axes (format -> channel mask/count -> rate).
    const auto formats = buildFormatPriorityList(requested, policy);
    const auto rates   = buildSampleRatePriorityList(requested, policy, mixFormat);
    const auto layouts = buildChannelLayouts(requested, policy, mixFormat);

    std::vector<AudioStreamFormat> candidates;
    candidates.reserve(formats.size() * rates.size() * layouts.size());

    // Priority order: preserve sample rate and channel count first, adapt bit depth first;
    // then adapt channel layout; finally adapt sample rate.
    for (uint32_t rate : rates) {
        for (const auto& [channels, mask] : layouts) {
            for (AudioFormat fmt : formats) {
                AudioStreamFormat candidate{rate, channels, fmt, mask};
                if (candidate == requested) {
                    continue;
                }
                appendUniqueFormat(candidates, candidate);
            }
        }
    }

    for (const AudioStreamFormat& candidate : candidates) {
        const FormatProbeResult candidateProbe = probe(candidate, shareMode);
        if (candidateProbe.status == FormatSupportStatus::Supported) {
            return buildResult(requested, candidate, mixFormat, shareMode,
                               FormatMatchKind::PreferredFallback, false);
        }
    }

    // 6. Final fallback: endpoint native mix format (when explicitly permitted by policy).
    if (policy.fallbackToMixFormat && mixFormat && mixFormat->isValid()) {
        const AudioStreamFormat normalizedMix = normalizeFormat(*mixFormat);
        const FormatProbeResult mixProbe = probe(normalizedMix, shareMode);
        if (mixProbe.status == FormatSupportStatus::Supported) {
            return buildResult(requested, normalizedMix, mixFormat, shareMode,
                               FormatMatchKind::MixFormatFallback, false);
        }
    }

    // 7. Clear diagnostic error explaining why negotiation failed.
    std::ostringstream oss;
    oss << "Failed to negotiate "
        << (shareMode == ShareMode::Exclusive ? "Exclusive" : "Shared")
        << "-mode audio format for " << requested.sampleRateHz << " Hz, "
        << requested.channelCount << " ch, " << getFormatName(requested.format)
        << " (channelMask=0x" << std::hex << requested.effectiveChannelMask() << std::dec << ")";
    if (mixFormat && mixFormat->isValid()) {
        oss << "; endpoint mix format is " << mixFormat->sampleRateHz << " Hz, "
            << mixFormat->channelCount << " ch, " << getFormatName(mixFormat->format);
    }
    throw WasapiException(ErrorCode::InvalidFormat, oss.str());
}

} // namespace wasapi
