/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Audio Device Implementation
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include <wasapi/device.h>
#include "com_initializer.h"
#include "format_converter.h"
#include "format_negotiator.h"
#include "wasapi_log.h"

#include <audioclient.h>
#include <audiopolicy.h>
#include <avrt.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace wasapi {

namespace {

[[nodiscard]] EDataFlow toDataFlow(DeviceType type) noexcept {
    return (type == DeviceType::Capture) ? eCapture : eRender;
}

[[nodiscard]] ERole toERole(DeviceRole role) noexcept {
    switch (role) {
        case DeviceRole::Multimedia:     return eMultimedia;
        case DeviceRole::Communications: return eCommunications;
        case DeviceRole::Console:
        default:                         return eConsole;
    }
}

[[nodiscard]] DeviceState toDeviceState(DWORD state) noexcept {
    switch (state) {
        case DEVICE_STATE_ACTIVE:     return DeviceState::Active;
        case DEVICE_STATE_DISABLED:   return DeviceState::Disabled;
        case DEVICE_STATE_NOTPRESENT: return DeviceState::NotPresent;
        case DEVICE_STATE_UNPLUGGED:  return DeviceState::Unplugged;
        default:                      return DeviceState::NotPresent;
    }
}

[[nodiscard]] DisconnectReason toDisconnectReason(AudioSessionDisconnectReason reason) noexcept {
    switch (reason) {
        case DisconnectReasonDeviceRemoval:         return DisconnectReason::DeviceRemoval;
        case DisconnectReasonServerShutdown:        return DisconnectReason::ServerShutdown;
        case DisconnectReasonFormatChanged:         return DisconnectReason::FormatChanged;
        case DisconnectReasonSessionLogoff:         return DisconnectReason::SessionLogoff;
        case DisconnectReasonSessionDisconnected:   return DisconnectReason::SessionDisconnected;
        case DisconnectReasonExclusiveModeOverride: return DisconnectReason::ExclusiveModeOverride;
        default:                                    return DisconnectReason::StreamError;
    }
}

[[nodiscard]] bool isFatalStreamHresult(HRESULT hr) noexcept {
    return hr == AUDCLNT_E_DEVICE_INVALIDATED ||
           hr == AUDCLNT_E_SERVICE_NOT_RUNNING ||
           hr == AUDCLNT_E_RESOURCES_INVALIDATED ||
           hr == AUDCLNT_E_ENDPOINT_CREATE_FAILED;
}

/// Overflow-safe conversion from IAudioClock ticks to frames at sampleRateHz.
[[nodiscard]] uint64_t clockTicksToFrames(
    uint64_t position, uint64_t frequency, uint32_t sampleRateHz) noexcept
{
    if (frequency == 0 || sampleRateHz == 0) {
        return 0;
    }
    const uint64_t wholeSeconds = position / frequency;
    const uint64_t remainder    = position % frequency;
    const uint64_t fracFrames   = static_cast<uint64_t>(
        (static_cast<long double>(remainder) * static_cast<long double>(sampleRateHz)) /
        static_cast<long double>(frequency));
    return wholeSeconds * sampleRateHz + fracFrames;
}

/// Overflow-safe conversion from QPC ticks to 100-nanosecond units.
/// Avoids 53-bit double/MSVC-long-double precision loss after long system uptime.
[[nodiscard]] uint64_t qpcTicksTo100ns(int64_t ticks, int64_t frequency) noexcept {
    if (ticks <= 0 || frequency <= 0) {
        return 0;
    }
    const uint64_t uTicks       = static_cast<uint64_t>(ticks);
    const uint64_t uFreq        = static_cast<uint64_t>(frequency);
    const uint64_t wholeSeconds = uTicks / uFreq;
    const uint64_t remainder    = uTicks % uFreq;
    return wholeSeconds * 10'000'000ULL + (remainder * 10'000'000ULL) / uFreq;
}

/// Thread-local RAII guard for MMCSS priority (always registers & reverts on the audio thread).
class MmcssGuard {
public:
    MmcssGuard() noexcept {
        DWORD taskIndex = 0;
        handle_ = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);
        if (!handle_) {
            taskIndex = 0;
            handle_ = AvSetMmThreadCharacteristicsW(L"Audio", &taskIndex);
        }
        if (handle_) {
            AvSetMmThreadPriority(handle_, AVRT_PRIORITY_CRITICAL);
        }
    }

    ~MmcssGuard() noexcept {
        if (handle_) {
            AvRevertMmThreadCharacteristics(handle_);
            handle_ = nullptr;
        }
    }

    MmcssGuard(const MmcssGuard&) = delete;
    MmcssGuard& operator=(const MmcssGuard&) = delete;

private:
    HANDLE handle_ = nullptr;
};

} // namespace

// ===========================================================================
// SessionEventSink - Thread-safe COM implementation of IAudioSessionEvents
// ===========================================================================

class SessionEventSink
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IAudioSessionEvents>
{
public:
    void configure(SessionEventCallback cb) noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        callback_ = std::move(cb);
        active_.store(true, std::memory_order_release);
    }

    void deactivate() noexcept {
        active_.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> lock(mutex_);
        callback_ = nullptr;
    }

    HRESULT STDMETHODCALLTYPE OnDisplayNameChanged(LPCWSTR, LPCGUID) noexcept override {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnIconPathChanged(LPCWSTR, LPCGUID) noexcept override {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnSimpleVolumeChanged(float, BOOL, LPCGUID) noexcept override {
        dispatch(SessionEventInfo{SessionEvent::VolumeChanged, DisconnectReason::None});
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnChannelVolumeChanged(
        DWORD, float[], DWORD, LPCGUID) noexcept override
    {
        dispatch(SessionEventInfo{SessionEvent::VolumeChanged, DisconnectReason::None});
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnGroupingParamChanged(LPCGUID, LPCGUID) noexcept override {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnStateChanged(AudioSessionState) noexcept override {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnSessionDisconnected(
        AudioSessionDisconnectReason disconnectReason) noexcept override
    {
        const DisconnectReason mapped = toDisconnectReason(disconnectReason);
        const SessionEvent evt = (mapped == DisconnectReason::FormatChanged)
            ? SessionEvent::FormatChanged
            : SessionEvent::Disconnected;
        dispatch(SessionEventInfo{evt, mapped});
        return S_OK;
    }

private:
    void dispatch(const SessionEventInfo& info) noexcept {
        SessionEventCallback cbCopy;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!active_.load(std::memory_order_acquire) || !callback_) {
                return;
            }
            cbCopy = callback_;
        }
        try {
            cbCopy(info);
        } catch (...) {
            // Never propagate C++ exceptions across COM boundaries.
        }
    }

    std::atomic<bool>    active_{false};
    std::mutex           mutex_;
    SessionEventCallback callback_;
};

// ===========================================================================
// Device::Impl (PIMPL)
// ===========================================================================

struct Device::Impl {
    // -- Configuration & resolved endpoint info ------------------------------
    DeviceConfig config_;
    DeviceInfo   deviceInfo_;

    // -- Negotiated format ---------------------------------------------------
    internal::FormatNegotiator::Win32NegotiationResult negotiation_{};

    // -- Core COM interfaces -------------------------------------------------
    internal::ComInitializer    comInit_;
    ComPtr<IMMDeviceEnumerator> deviceEnumerator_;
    ComPtr<IMMDevice>           device_;
    ComPtr<IAudioClient3>       audioClient_;
    ComPtr<IAudioRenderClient>  renderClient_;
    ComPtr<IAudioCaptureClient> captureClient_;

    // -- Optional COM services -----------------------------------------------
    ComPtr<ISimpleAudioVolume>     simpleVolume_;
    ComPtr<IAudioStreamVolume>     streamVolume_;
    ComPtr<IAudioMeterInformation> meterInfo_;
    ComPtr<IAudioClock>            audioClock_;
    ComPtr<IAudioClockAdjustment>  clockAdjustment_;
    ComPtr<IAudioSessionControl>   sessionControl_;

    // -- Session event listener ----------------------------------------------
    ComPtr<SessionEventSink> sessionSink_;
    std::mutex               sessionCallbackMutex_;
    SessionEventCallback     sessionCallback_;

    // -- Event-driven RT thread ----------------------------------------------
    HANDLE            audioEvent_ = nullptr;
    std::thread       audioThread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> shouldStop_{false};
    std::atomic<bool> streamHealthy_{true};

    // -- Timing & buffer geometry --------------------------------------------
    UINT32         bufferFrames_          = 0;
    UINT32         enginePeriodFrames_    = 0;
    REFERENCE_TIME defaultDevicePeriod_   = 0;
    REFERENCE_TIME minDevicePeriod_       = 0;
    bool           usedLowLatencyShared_  = false;
    bool           bufferPrimed_          = false;
    int64_t        qpcFrequency_          = 1;

    // -- Lock-free real-time diagnostics -------------------------------------
    std::atomic<uint64_t> totalFramesProcessed_{0};
    std::atomic<uint64_t> callbackCount_{0};
    std::atomic<uint32_t> underrunCount_{0};
    std::atomic<uint32_t> overrunCount_{0};
    std::atomic<uint32_t> timestampErrorCount_{0};
    std::atomic<uint32_t> silentPacketCount_{0};
    std::atomic<int64_t>  lastCallbackTicks_{0};
    std::atomic<int64_t>  maxCallbackTicks_{0};

    // -- Pre-allocated RT scratch buffers (zero RT-thread allocations) -------
    std::vector<float> conversionBuffer_;
    std::vector<float> silenceBuffer_;

    // -- User audio callback (immutable while running) -----------------------
    AudioCallback callback_;

    explicit Impl(const DeviceConfig& config) : config_(config) {
        if (!config_.isValid()) {
            throw WasapiException(ErrorCode::InvalidParameter,
                "Invalid DeviceConfig");
        }
        LARGE_INTEGER freq{};
        if (QueryPerformanceFrequency(&freq) && freq.QuadPart > 0) {
            qpcFrequency_ = freq.QuadPart;
        }
    }

    ~Impl() {
        stopThreadAndClient();
        releaseResources();
    }

    void resetStats() noexcept {
        totalFramesProcessed_.store(0, std::memory_order_relaxed);
        callbackCount_.store(0, std::memory_order_relaxed);
        underrunCount_.store(0, std::memory_order_relaxed);
        overrunCount_.store(0, std::memory_order_relaxed);
        timestampErrorCount_.store(0, std::memory_order_relaxed);
        silentPacketCount_.store(0, std::memory_order_relaxed);
        lastCallbackTicks_.store(0, std::memory_order_relaxed);
        maxCallbackTicks_.store(0, std::memory_order_relaxed);
    }

    void unregisterSessionEvents() noexcept {
        if (sessionSink_) {
            sessionSink_->deactivate();
        }
        if (sessionControl_ && sessionSink_) {
            sessionControl_->UnregisterAudioSessionNotification(sessionSink_.Get());
        }
        sessionSink_.Reset();
    }

    void registerSessionEvents() {
        unregisterSessionEvents();

        SessionEventCallback cbCopy;
        {
            std::lock_guard<std::mutex> lock(sessionCallbackMutex_);
            cbCopy = sessionCallback_;
        }
        if (!sessionControl_ || !cbCopy) {
            return;
        }

        sessionSink_ = Microsoft::WRL::Make<SessionEventSink>();
        if (!sessionSink_) {
            return;
        }
        sessionSink_->configure(std::move(cbCopy));

        const HRESULT hr =
            sessionControl_->RegisterAudioSessionNotification(sessionSink_.Get());
        if (FAILED(hr)) {
            sessionSink_->deactivate();
            sessionSink_.Reset();
            WASAPI_LOG_WARNING("Failed to register IAudioSessionEvents (hr=0x%08lX)",
                               static_cast<unsigned long>(hr));
        }
    }

    void notifySessionEventDirectly(const SessionEventInfo& info) noexcept {
        SessionEventCallback cbCopy;
        {
            std::lock_guard<std::mutex> lock(sessionCallbackMutex_);
            cbCopy = sessionCallback_;
        }
        if (!cbCopy) {
            return;
        }
        try {
            cbCopy(info);
        } catch (...) {
        }
    }

    void stopThreadAndClient() noexcept {
        shouldStop_.store(true, std::memory_order_release);
        if (audioEvent_) {
            SetEvent(audioEvent_);
        }
        if (audioThread_.joinable()) {
            audioThread_.join();
        }
        if (audioClient_) {
            audioClient_->Stop();
        }
        running_.store(false, std::memory_order_release);
    }

    void releaseResources() noexcept {
        unregisterSessionEvents();

        sessionControl_.Reset();
        clockAdjustment_.Reset();
        audioClock_.Reset();
        meterInfo_.Reset();
        streamVolume_.Reset();
        simpleVolume_.Reset();
        captureClient_.Reset();
        renderClient_.Reset();
        audioClient_.Reset();
        device_.Reset();
        deviceEnumerator_.Reset();

        if (audioEvent_) {
            CloseHandle(audioEvent_);
            audioEvent_ = nullptr;
        }

        bufferFrames_         = 0;
        enginePeriodFrames_   = 0;
        usedLowLatencyShared_ = false;
        bufferPrimed_         = false;
        conversionBuffer_.clear();
        conversionBuffer_.shrink_to_fit();
        silenceBuffer_.clear();
        silenceBuffer_.shrink_to_fit();
    }

    // ========================================================================
    // Initialization
    // ========================================================================

    void initializeAll() {
        streamHealthy_.store(true, std::memory_order_release);
        initializeDevice();
        initializeAudioClient();
        initializeEventDriven();
        resetStats();
    }

    void initializeDevice() {
        HRESULT hr = CoCreateInstance(
            __uuidof(MMDeviceEnumerator),
            nullptr,
            CLSCTX_ALL,
            IID_PPV_ARGS(&deviceEnumerator_));
        WASAPI_CHECK_HR(hr, "Failed to create IMMDeviceEnumerator");

        const EDataFlow dataFlow = toDataFlow(config_.deviceType);
        const ERole     role     = toERole(config_.deviceRole);

        if (config_.deviceId == L"default") {
            hr = deviceEnumerator_->GetDefaultAudioEndpoint(dataFlow, role, &device_);
        } else {
            hr = deviceEnumerator_->GetDevice(config_.deviceId.c_str(), &device_);
        }
        WASAPI_CHECK_HR(hr, "Failed to acquire audio endpoint");

        // Resolve the real endpoint ID (critical for matching DeviceWatcher events).
        std::wstring resolvedId;
        LPWSTR rawId = nullptr;
        if (SUCCEEDED(device_->GetId(&rawId)) && rawId) {
            resolvedId = rawId;
            CoTaskMemFree(rawId);
        }

        // Resolve default endpoint ID to accurately populate isDefault.
        std::wstring defaultId;
        ComPtr<IMMDevice> defaultDev;
        if (SUCCEEDED(deviceEnumerator_->GetDefaultAudioEndpoint(dataFlow, role, &defaultDev)) &&
            defaultDev)
        {
            LPWSTR rawDefId = nullptr;
            if (SUCCEEDED(defaultDev->GetId(&rawDefId)) && rawDefId) {
                defaultId = rawDefId;
                CoTaskMemFree(rawDefId);
            }
        }

        // Read friendly name
        std::wstring friendlyName = L"Unknown Device";
        ComPtr<IPropertyStore> props;
        if (SUCCEEDED(device_->OpenPropertyStore(STGM_READ, &props)) && props) {
            PROPVARIANT varName;
            PropVariantInit(&varName);
            if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &varName))) {
                if (varName.vt == VT_LPWSTR && varName.pwszVal) {
                    friendlyName = varName.pwszVal;
                }
                PropVariantClear(&varName);
            }
        }

        DWORD rawState = DEVICE_STATE_ACTIVE;
        device_->GetState(&rawState);

        deviceInfo_.id        = !resolvedId.empty() ? resolvedId : config_.deviceId;
        deviceInfo_.name      = std::move(friendlyName);
        deviceInfo_.type      = config_.deviceType;
        deviceInfo_.role      = config_.deviceRole;
        deviceInfo_.state     = toDeviceState(rawState);
        deviceInfo_.isDefault = (config_.deviceId == L"default") ||
                                (!defaultId.empty() && deviceInfo_.id == defaultId);

        WASAPI_LOG_INFO("Device acquired: %ls", deviceInfo_.name.c_str());
    }

    void activateAudioClient() {
        audioClient_.Reset();
        const HRESULT hr = device_->Activate(
            __uuidof(IAudioClient3),
            CLSCTX_ALL,
            nullptr,
            reinterpret_cast<void**>(audioClient_.GetAddressOf()));
        WASAPI_CHECK_HR(hr, "Failed to activate IAudioClient3");
    }

    void initializeAudioClient() {
        activateAudioClient();

        // Negotiate format cleanly according to Shared/Exclusive policy.
        negotiation_ = internal::FormatNegotiator::negotiate(audioClient_, config_);
        const AudioStreamFormat& activeFmt = negotiation_.negotiated.stream;
        const WAVEFORMATEX* waveFormatPtr  = &negotiation_.waveFormat.Format;

        WASAPI_LOG_INFO(
            "Negotiated stream format: %u Hz, %u ch, %s, mask=0x%X (exact=%s, autoConvert=%s)",
            activeFmt.sampleRateHz,
            activeFmt.channelCount,
            getFormatName(activeFmt.format),
            activeFmt.effectiveChannelMask(),
            negotiation_.negotiated.exactMatch ? "yes" : "no",
            negotiation_.negotiated.usesWindowsAutoConvert ? "yes" : "no");

        defaultDevicePeriod_ = 0;
        minDevicePeriod_     = 0;
        audioClient_->GetDevicePeriod(&defaultDevicePeriod_, &minDevicePeriod_);

        const bool isExclusive = (config_.shareMode == ShareMode::Exclusive);
        usedLowLatencyShared_  = false;
        enginePeriodFrames_    = 0;

        // Compute requested buffer duration in 100-ns units.
        REFERENCE_TIME requestedDurationHns = 0;
        if (config_.bufferSizeFrames > 0) {
            requestedDurationHns = static_cast<REFERENCE_TIME>(std::llround(
                (10'000'000.0 * static_cast<double>(config_.bufferSizeFrames)) /
                static_cast<double>(activeFmt.sampleRateHz)));
        } else {
            requestedDurationHns = static_cast<REFERENCE_TIME>(config_.bufferSizeMs) * 10000;
        }

        // Attempt IAudioClient3::InitializeSharedAudioStream for low-latency Shared Mode
        // when eligible (not Loopback and not RateAdjust, per Microsoft docs).
        bool initialized = false;
        if (!isExclusive &&
            config_.enableLowLatencyShared &&
            config_.deviceType != DeviceType::Loopback &&
            !config_.enableRateAdjust)
        {
            UINT32 defaultPeriod = 0;
            UINT32 fundamental   = 0;
            UINT32 minPeriod     = 0;
            UINT32 maxPeriod     = 0;

            if (SUCCEEDED(audioClient_->GetSharedModeEnginePeriod(
                    waveFormatPtr, &defaultPeriod, &fundamental, &minPeriod, &maxPeriod)) &&
                fundamental > 0 && minPeriod > 0 && maxPeriod >= minPeriod)
            {
                const UINT32 desiredFrames = (config_.bufferSizeFrames > 0)
                    ? config_.bufferSizeFrames
                    : static_cast<UINT32>(std::max<int64_t>(
                          1,
                          std::llround(static_cast<double>(config_.bufferSizeMs) *
                                       static_cast<double>(activeFmt.sampleRateHz) / 1000.0)));

                UINT32 clamped = std::clamp(desiredFrames, minPeriod, maxPeriod);
                // Align to integral multiple of fundamental period within [minPeriod, maxPeriod].
                UINT32 aligned = ((clamped + fundamental - 1U) / fundamental) * fundamental;
                if (aligned > maxPeriod) {
                    aligned = (maxPeriod / fundamental) * fundamental;
                }
                if (aligned < minPeriod) {
                    aligned = minPeriod;
                }

                DWORD sharedFlags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
                if (negotiation_.negotiated.usesWindowsAutoConvert) {
                    sharedFlags |= AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                   AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
                }

                const HRESULT hrLowLat = audioClient_->InitializeSharedAudioStream(
                    sharedFlags, aligned, waveFormatPtr, nullptr);
                if (SUCCEEDED(hrLowLat)) {
                    initialized           = true;
                    usedLowLatencyShared_ = true;
                    enginePeriodFrames_   = aligned;
                    WASAPI_LOG_INFO(
                        "Initialized IAudioClient3 low-latency shared stream: period=%u frames (min=%u, default=%u)",
                        aligned, minPeriod, defaultPeriod);
                } else {
                    WASAPI_LOG_WARNING(
                        "InitializeSharedAudioStream returned 0x%08lX; falling back to IAudioClient::Initialize",
                        static_cast<unsigned long>(hrLowLat));
                    // Re-activate clean client instance before fallback Initialize().
                    activateAudioClient();
                }
            }
        }

        // Standard IAudioClient::Initialize path (Exclusive Mode, Loopback, RateAdjust, or fallback).
        if (!initialized) {
            DWORD streamFlags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
            if (config_.deviceType == DeviceType::Loopback) {
                streamFlags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
            }
            if (!isExclusive && negotiation_.negotiated.usesWindowsAutoConvert) {
                streamFlags |= AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                               AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
            }
            if (!isExclusive && config_.enableRateAdjust &&
                config_.deviceType == DeviceType::Playback)
            {
                streamFlags |= AUDCLNT_STREAMFLAGS_RATEADJUST;
            }

            if (isExclusive && minDevicePeriod_ > 0 && requestedDurationHns < minDevicePeriod_) {
                requestedDurationHns = minDevicePeriod_;
            }

            const AUDCLNT_SHAREMODE audMode =
                isExclusive ? AUDCLNT_SHAREMODE_EXCLUSIVE : AUDCLNT_SHAREMODE_SHARED;
            const REFERENCE_TIME periodicity = isExclusive ? requestedDurationHns : 0;

            HRESULT hr = audioClient_->Initialize(
                audMode, streamFlags, requestedDurationHns, periodicity, waveFormatPtr, nullptr);

            // Official Microsoft protocol for AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED in Exclusive Mode.
            if (isExclusive && hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
                UINT32 alignedFrames = 0;
                const HRESULT hrSize = audioClient_->GetBufferSize(&alignedFrames);
                WASAPI_CHECK_HR(hrSize, "Failed to query aligned buffer size in Exclusive mode");

                const REFERENCE_TIME alignedDuration = static_cast<REFERENCE_TIME>(
                    (10'000'000.0 * static_cast<double>(alignedFrames)) /
                    static_cast<double>(activeFmt.sampleRateHz) + 0.5);

                WASAPI_LOG_INFO(
                    "Exclusive buffer misaligned; retrying with hardware-aligned %u frames",
                    alignedFrames);

                activateAudioClient();
                hr = audioClient_->Initialize(
                    audMode, streamFlags, alignedDuration, alignedDuration, waveFormatPtr, nullptr);
            }

            WASAPI_CHECK_HR(hr, "Failed to initialize IAudioClient");
        }

        HRESULT hr = audioClient_->GetBufferSize(&bufferFrames_);
        WASAPI_CHECK_HR(hr, "Failed to query audio buffer size");

        // Query exact shared-mode engine period if not already known.
        if (!isExclusive && enginePeriodFrames_ == 0) {
            WAVEFORMATEX* currentEngineFmt = nullptr;
            UINT32 currentPeriod = 0;
            if (SUCCEEDED(audioClient_->GetCurrentSharedModeEnginePeriod(
                    &currentEngineFmt, &currentPeriod)))
            {
                enginePeriodFrames_ = currentPeriod;
                if (currentEngineFmt) {
                    CoTaskMemFree(currentEngineFmt);
                }
            }
        }
        if (enginePeriodFrames_ == 0) {
            if (isExclusive) {
                enginePeriodFrames_ = bufferFrames_;
            } else if (defaultDevicePeriod_ > 0) {
                enginePeriodFrames_ = static_cast<UINT32>(std::max<int64_t>(
                    1,
                    std::llround((static_cast<double>(defaultDevicePeriod_) / 10'000'000.0) *
                                 static_cast<double>(activeFmt.sampleRateHz))));
            } else {
                enginePeriodFrames_ = bufferFrames_;
            }
        }

        WASAPI_LOG_INFO(
            "Audio client ready: buffer=%u frames, period=%u frames, rate=%u Hz",
            bufferFrames_, enginePeriodFrames_, activeFmt.sampleRateHz);

        // Pre-allocate scratch buffers (never allocate on RT thread).
        const size_t maxSamples =
            static_cast<size_t>(bufferFrames_) * activeFmt.channelCount;
        if (activeFmt.format != AudioFormat::Float32) {
            conversionBuffer_.assign(maxSamples, 0.0f);
        } else {
            conversionBuffer_.clear();
        }
        silenceBuffer_.assign(maxSamples, 0.0f);

        // Acquire required stream client service.
        if (config_.deviceType == DeviceType::Playback) {
            hr = audioClient_->GetService(
                __uuidof(IAudioRenderClient),
                reinterpret_cast<void**>(renderClient_.GetAddressOf()));
            WASAPI_CHECK_HR(hr, "Failed to acquire IAudioRenderClient");
        } else {
            hr = audioClient_->GetService(
                __uuidof(IAudioCaptureClient),
                reinterpret_cast<void**>(captureClient_.GetAddressOf()));
            WASAPI_CHECK_HR(hr, "Failed to acquire IAudioCaptureClient");
        }

        // Acquire optional services (best-effort).
        if (config_.deviceType == DeviceType::Playback) {
            audioClient_->GetService(
                __uuidof(ISimpleAudioVolume),
                reinterpret_cast<void**>(simpleVolume_.GetAddressOf()));
            audioClient_->GetService(
                __uuidof(IAudioStreamVolume),
                reinterpret_cast<void**>(streamVolume_.GetAddressOf()));
            if (config_.enableRateAdjust && !isExclusive) {
                audioClient_->GetService(
                    __uuidof(IAudioClockAdjustment),
                    reinterpret_cast<void**>(clockAdjustment_.GetAddressOf()));
            }
        }

        device_->Activate(
            __uuidof(IAudioMeterInformation),
            CLSCTX_ALL,
            nullptr,
            reinterpret_cast<void**>(meterInfo_.GetAddressOf()));

        audioClient_->GetService(
            __uuidof(IAudioClock),
            reinterpret_cast<void**>(audioClock_.GetAddressOf()));

        audioClient_->GetService(
            __uuidof(IAudioSessionControl),
            reinterpret_cast<void**>(sessionControl_.GetAddressOf()));
    }

    void initializeEventDriven() {
        audioEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!audioEvent_) {
            throw WasapiException(ErrorCode::InitializationFailed,
                "Failed to create audio event handle");
        }
        const HRESULT hr = audioClient_->SetEventHandle(audioEvent_);
        WASAPI_CHECK_HR(hr, "Failed to set audio client event handle");
    }

    void primePlaybackBuffer() noexcept {
        if (config_.deviceType != DeviceType::Playback || !renderClient_ || bufferPrimed_) {
            return;
        }
        BYTE* buffer = nullptr;
        if (SUCCEEDED(renderClient_->GetBuffer(bufferFrames_, &buffer))) {
            renderClient_->ReleaseBuffer(bufferFrames_, AUDCLNT_BUFFERFLAGS_SILENT);
            bufferPrimed_ = true;
        }
    }

    // ========================================================================
    // Real-time audio thread helpers (zero allocations, zero locks)
    // ========================================================================

    void recordCallbackTiming(int64_t elapsedTicks) noexcept {
        lastCallbackTicks_.store(elapsedTicks, std::memory_order_relaxed);
        int64_t prevMax = maxCallbackTicks_.load(std::memory_order_relaxed);
        while (elapsedTicks > prevMax &&
               !maxCallbackTicks_.compare_exchange_weak(
                   prevMax, elapsedTicks, std::memory_order_relaxed))
        {
        }
    }

    void convertFloatToDevice(const float* src, BYTE* dst, size_t sampleCount) const noexcept {
        switch (negotiation_.negotiated.stream.format) {
            case AudioFormat::Int16:
                internal::AudioFormatConverter::float32ToInt16(
                    src, reinterpret_cast<int16_t*>(dst), sampleCount);
                break;
            case AudioFormat::Int24:
                internal::AudioFormatConverter::float32ToInt24(
                    src, reinterpret_cast<int32_t*>(dst), sampleCount);
                break;
            case AudioFormat::Int24Packed:
                internal::AudioFormatConverter::float32ToInt24Packed(
                    src, static_cast<uint8_t*>(dst), sampleCount);
                break;
            case AudioFormat::Int32:
                internal::AudioFormatConverter::float32ToInt32(
                    src, reinterpret_cast<int32_t*>(dst), sampleCount);
                break;
            case AudioFormat::Float32:
                break;
        }
    }

    void convertDeviceToFloat(const BYTE* src, float* dst, size_t sampleCount) const noexcept {
        switch (negotiation_.negotiated.stream.format) {
            case AudioFormat::Int16:
                internal::AudioFormatConverter::int16ToFloat32(
                    reinterpret_cast<const int16_t*>(src), dst, sampleCount);
                break;
            case AudioFormat::Int24:
                internal::AudioFormatConverter::int24ToFloat32(
                    reinterpret_cast<const int32_t*>(src), dst, sampleCount);
                break;
            case AudioFormat::Int24Packed:
                internal::AudioFormatConverter::int24PackedToFloat32(
                    static_cast<const uint8_t*>(src), dst, sampleCount);
                break;
            case AudioFormat::Int32:
                internal::AudioFormatConverter::int32ToFloat32(
                    reinterpret_cast<const int32_t*>(src), dst, sampleCount);
                break;
            case AudioFormat::Float32:
                break;
        }
    }

    // ========================================================================
    // Real-time audio thread entry
    // ========================================================================

    void audioThreadFunction() noexcept {
        bool streamFaulted = false;

        try {
            internal::ComInitializer threadCom;
            MmcssGuard mmcss;

            if (config_.deviceType == DeviceType::Playback) {
                streamFaulted = playbackLoop();
            } else {
                streamFaulted = captureLoop();
            }
        } catch (...) {
            streamFaulted = true;
        }

        if (streamFaulted) {
            streamHealthy_.store(false, std::memory_order_release);
            running_.store(false, std::memory_order_release);
            notifySessionEventDirectly(SessionEventInfo{
                SessionEvent::DeviceInvalidated,
                DisconnectReason::DeviceRemoval
            });
        }
    }

    /// Returns true if exited due to a fatal device/service error.
    bool playbackLoop() noexcept {
        const AudioStreamFormat& fmt   = negotiation_.negotiated.stream;
        const size_t bytesPerFrame     = fmt.bytesPerFrame();
        const bool   isExclusive       = (config_.shareMode == ShareMode::Exclusive);
        const DWORD  waitTimeoutMs     = std::max<DWORD>(
            100U,
            static_cast<DWORD>(
                (static_cast<uint64_t>(bufferFrames_) * 4000ULL) / fmt.sampleRateHz));

        uint64_t renderedFrames = 0;

        while (!shouldStop_.load(std::memory_order_acquire)) {
            const DWORD waitResult = WaitForSingleObject(audioEvent_, waitTimeoutMs);
            if (shouldStop_.load(std::memory_order_acquire)) {
                break;
            }
            if (waitResult == WAIT_TIMEOUT) {
                underrunCount_.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            if (waitResult != WAIT_OBJECT_0) {
                return true;
            }

            UINT32 availableFrames = bufferFrames_;
            if (!isExclusive) {
                UINT32 padding = 0;
                const HRESULT hrPad = audioClient_->GetCurrentPadding(&padding);
                if (FAILED(hrPad)) {
                    if (isFatalStreamHresult(hrPad)) {
                        return true;
                    }
                    continue;
                }
                if (padding == 0 && callbackCount_.load(std::memory_order_relaxed) > 0) {
                    underrunCount_.fetch_add(1, std::memory_order_relaxed);
                }
                availableFrames = (padding < bufferFrames_) ? (bufferFrames_ - padding) : 0;
            }

            if (availableFrames == 0) {
                continue;
            }

            BYTE* deviceBuffer = nullptr;
            const HRESULT hrBuf = renderClient_->GetBuffer(availableFrames, &deviceBuffer);
            if (FAILED(hrBuf)) {
                if (isFatalStreamHresult(hrBuf)) {
                    return true;
                }
                continue;
            }

            if (!deviceBuffer || !callback_) {
                const HRESULT hrRel =
                    renderClient_->ReleaseBuffer(availableFrames, AUDCLNT_BUFFERFLAGS_SILENT);
                if (FAILED(hrRel) && isFatalStreamHresult(hrRel)) {
                    return true;
                }
                renderedFrames += availableFrames;
                totalFramesProcessed_.fetch_add(availableFrames, std::memory_order_relaxed);
                continue;
            }

            LARGE_INTEGER t0{};
            LARGE_INTEGER t1{};
            QueryPerformanceCounter(&t0);

            const uint64_t seq = callbackCount_.fetch_add(1, std::memory_order_relaxed) + 1;
            const uint64_t qpc100ns = qpcTicksTo100ns(t0.QuadPart, qpcFrequency_);

            // Process in bounded chunks <= bufferFrames_ so conversionBuffer_ never overflows.
            UINT32 framesRemaining = availableFrames;
            UINT32 frameOffset     = 0;

            while (framesRemaining > 0) {
                const UINT32 chunkFrames = std::min(framesRemaining, bufferFrames_);
                const size_t chunkSamples =
                    static_cast<size_t>(chunkFrames) * fmt.channelCount;

                AudioCallbackInfo info;
                info.sampleRateHz         = fmt.sampleRateHz;
                info.channelCount         = fmt.channelCount;
                info.devicePositionFrames = renderedFrames + frameOffset;
                info.qpcTimestamp100ns    = qpc100ns;
                info.callbackSequence     = seq;

                BYTE* chunkDst = deviceBuffer + static_cast<size_t>(frameOffset) * bytesPerFrame;

                if (fmt.format == AudioFormat::Float32) {
                    callback_(reinterpret_cast<float*>(chunkDst), chunkFrames, info);
                } else {
                    float* scratch = conversionBuffer_.data();
                    callback_(scratch, chunkFrames, info);
                    convertFloatToDevice(scratch, chunkDst, chunkSamples);
                }

                frameOffset     += chunkFrames;
                framesRemaining -= chunkFrames;
            }

            QueryPerformanceCounter(&t1);
            recordCallbackTiming(t1.QuadPart - t0.QuadPart);

            const HRESULT hrRel = renderClient_->ReleaseBuffer(availableFrames, 0);
            if (FAILED(hrRel) && isFatalStreamHresult(hrRel)) {
                return true;
            }

            renderedFrames += availableFrames;
            totalFramesProcessed_.fetch_add(availableFrames, std::memory_order_relaxed);
        }

        return false;
    }

    /// Returns true if exited due to a fatal device/service error.
    bool captureLoop() noexcept {
        const AudioStreamFormat& fmt = negotiation_.negotiated.stream;
        const size_t bytesPerFrame   = fmt.bytesPerFrame();
        const bool   isExclusive     = (config_.shareMode == ShareMode::Exclusive);
        const DWORD  waitTimeoutMs   = 100U;

        while (!shouldStop_.load(std::memory_order_acquire)) {
            const DWORD waitResult = WaitForSingleObject(audioEvent_, waitTimeoutMs);
            if (shouldStop_.load(std::memory_order_acquire)) {
                break;
            }
            if (waitResult == WAIT_TIMEOUT) {
                // Normal on silent loopback or idle capture endpoints.
                continue;
            }
            if (waitResult != WAIT_OBJECT_0) {
                return true;
            }

            UINT32 packetFrames = 0;
            if (!isExclusive) {
                const HRESULT hrNext = captureClient_->GetNextPacketSize(&packetFrames);
                if (FAILED(hrNext)) {
                    if (isFatalStreamHresult(hrNext)) {
                        return true;
                    }
                    continue;
                }
            }

            while ((isExclusive || packetFrames > 0) &&
                   !shouldStop_.load(std::memory_order_acquire))
            {
                BYTE*  deviceBuffer   = nullptr;
                UINT32 numFrames      = 0;
                DWORD  flags          = 0;
                UINT64 devicePosition = 0;
                UINT64 qpcPosition    = 0;

                HRESULT hr = captureClient_->GetBuffer(
                    &deviceBuffer, &numFrames, &flags, &devicePosition, &qpcPosition);
                if (hr == AUDCLNT_S_BUFFER_EMPTY) {
                    // Per WASAPI contract: do not call ReleaseBuffer on AUDCLNT_S_BUFFER_EMPTY.
                    break;
                }
                if (FAILED(hr)) {
                    if (isFatalStreamHresult(hr)) {
                        return true;
                    }
                    break;
                }

                const bool isSilent =
                    ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0) || (deviceBuffer == nullptr);
                const bool isDiscontinuity = (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) != 0;
                const bool isTsError       = (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) != 0;

                if (isDiscontinuity) {
                    overrunCount_.fetch_add(1, std::memory_order_relaxed);
                }
                if (isTsError) {
                    timestampErrorCount_.fetch_add(1, std::memory_order_relaxed);
                }
                if (isSilent) {
                    silentPacketCount_.fetch_add(1, std::memory_order_relaxed);
                }

                LARGE_INTEGER t0{};
                LARGE_INTEGER t1{};
                QueryPerformanceCounter(&t0);

                if (callback_ && numFrames > 0) {
                    const uint64_t seq = callbackCount_.fetch_add(1, std::memory_order_relaxed) + 1;

                    // Process in bounded chunks <= bufferFrames_ (prevents overflow if driver
                    // ever emits a packet larger than bufferFrames_).
                    UINT32 framesRemaining = numFrames;
                    UINT32 frameOffset     = 0;

                    while (framesRemaining > 0) {
                        const UINT32 chunkFrames = std::min(framesRemaining, bufferFrames_);
                        const size_t chunkSamples =
                            static_cast<size_t>(chunkFrames) * fmt.channelCount;

                        AudioCallbackInfo info;
                        info.sampleRateHz         = fmt.sampleRateHz;
                        info.channelCount         = fmt.channelCount;
                        info.devicePositionFrames = devicePosition + frameOffset;
                        info.qpcTimestamp100ns    = qpcPosition;
                        info.callbackSequence     = seq;
                        info.silent               = isSilent;
                        info.discontinuity        = (frameOffset == 0) && isDiscontinuity;
                        info.timestampError       = isTsError;

                        if (isSilent) {
                            std::fill_n(silenceBuffer_.data(), chunkSamples, 0.0f);
                            callback_(silenceBuffer_.data(), chunkFrames, info);
                        } else if (fmt.format == AudioFormat::Float32) {
                            float* floatPtr = reinterpret_cast<float*>(
                                deviceBuffer + static_cast<size_t>(frameOffset) * bytesPerFrame);
                            callback_(floatPtr, chunkFrames, info);
                        } else {
                            const BYTE* chunkSrc =
                                deviceBuffer + static_cast<size_t>(frameOffset) * bytesPerFrame;
                            float* scratch = conversionBuffer_.data();
                            convertDeviceToFloat(chunkSrc, scratch, chunkSamples);
                            callback_(scratch, chunkFrames, info);
                        }

                        frameOffset     += chunkFrames;
                        framesRemaining -= chunkFrames;
                    }
                }

                QueryPerformanceCounter(&t1);
                recordCallbackTiming(t1.QuadPart - t0.QuadPart);

                hr = captureClient_->ReleaseBuffer(numFrames);
                if (FAILED(hr) && isFatalStreamHresult(hr)) {
                    return true;
                }

                totalFramesProcessed_.fetch_add(numFrames, std::memory_order_relaxed);

                if (isExclusive) {
                    // Exclusive event-driven capture delivers one hardware period per wake.
                    break;
                }

                hr = captureClient_->GetNextPacketSize(&packetFrames);
                if (FAILED(hr)) {
                    if (isFatalStreamHresult(hr)) {
                        return true;
                    }
                    break;
                }
            }
        }

        return false;
    }
};

// ===========================================================================
// Device public API
// ===========================================================================

std::unique_ptr<Device> Device::create(const DeviceConfig& config) {
    auto device = std::unique_ptr<Device>(new Device(config));
    device->pimpl_->initializeAll();
    WASAPI_LOG_INFO("Device created successfully");
    return device;
}

Device::Device(const DeviceConfig& config)
    : pimpl_(std::make_unique<Impl>(config))
{}

Device::~Device() = default;
Device::Device(Device&&) noexcept = default;
Device& Device::operator=(Device&&) noexcept = default;

bool Device::start() {
    if (!pimpl_) {
        throw WasapiException(ErrorCode::NotInitialized, "Device has been moved from");
    }
    if (pimpl_->running_.load(std::memory_order_acquire)) {
        return true;
    }
    if (!pimpl_->callback_) {
        throw WasapiException(ErrorCode::NotInitialized, "Audio callback not set");
    }
    if (!pimpl_->audioClient_) {
        throw WasapiException(ErrorCode::NotInitialized, "Audio client not initialized");
    }

    // Join any previously faulted thread before starting anew.
    if (pimpl_->audioThread_.joinable()) {
        pimpl_->audioThread_.join();
    }

    pimpl_->registerSessionEvents();
    pimpl_->primePlaybackBuffer();

    // Clear any stale signal left by a previous stop() before starting the stream.
    if (pimpl_->audioEvent_) {
        ResetEvent(pimpl_->audioEvent_);
    }

    const HRESULT hr = pimpl_->audioClient_->Start();
    WASAPI_CHECK_HR(hr, "Failed to start IAudioClient");

    pimpl_->streamHealthy_.store(true, std::memory_order_release);
    pimpl_->shouldStop_.store(false, std::memory_order_release);
    pimpl_->running_.store(true, std::memory_order_release);

    // Capture the stable Impl pointer so moving Device while running remains safe.
    Impl* const impl = pimpl_.get();
    pimpl_->audioThread_ = std::thread([impl]() {
        impl->audioThreadFunction();
    });

    WASAPI_LOG_INFO("Audio streaming started");
    return true;
}

void Device::stop() noexcept {
    if (!pimpl_) {
        return;
    }
    const bool hadWork =
        pimpl_->running_.load(std::memory_order_acquire) ||
        pimpl_->audioThread_.joinable();
    pimpl_->stopThreadAndClient();
    if (hadWork) {
        WASAPI_LOG_INFO("Audio streaming stopped");
    }
}

void Device::reset() {
    if (!pimpl_) {
        throw WasapiException(ErrorCode::NotInitialized, "Device has been moved from");
    }
    const bool wasRunning = pimpl_->running_.load(std::memory_order_acquire);
    if (wasRunning || pimpl_->audioThread_.joinable()) {
        stop();
    }

    const HRESULT hr = pimpl_->audioClient_->Reset();
    WASAPI_CHECK_HR(hr, "Failed to reset IAudioClient");

    pimpl_->bufferPrimed_ = false;
    pimpl_->resetStats();

    if (wasRunning) {
        start(); // start() calls primePlaybackBuffer() once
    } else {
        pimpl_->primePlaybackBuffer();
    }

    WASAPI_LOG_INFO("Audio client reset");
}

void Device::reopen(bool autoStart) {
    if (!pimpl_) {
        throw WasapiException(ErrorCode::NotInitialized, "Device has been moved from");
    }
    const bool wasRunning = pimpl_->running_.load(std::memory_order_acquire);
    stop();
    pimpl_->releaseResources();
    pimpl_->initializeAll();

    if ((wasRunning || autoStart) && pimpl_->callback_) {
        start();
    }
    WASAPI_LOG_INFO("Device reopened successfully");
}

void Device::switchDevice(const std::wstring& newDeviceId, bool autoStart) {
    if (!pimpl_) {
        throw WasapiException(ErrorCode::NotInitialized, "Device has been moved from");
    }
    if (newDeviceId.empty()) {
        throw WasapiException(ErrorCode::InvalidParameter, "Target deviceId must not be empty");
    }
    pimpl_->config_.deviceId = newDeviceId;
    reopen(autoStart);
}

void Device::setCallback(AudioCallback callback) {
    if (!pimpl_) {
        throw WasapiException(ErrorCode::NotInitialized, "Device has been moved from");
    }
    if (pimpl_->running_.load(std::memory_order_acquire)) {
        throw WasapiException(ErrorCode::AlreadyInitialized,
            "Cannot change audio callback while running; call stop() first");
    }
    pimpl_->callback_ = std::move(callback);
}

void Device::setSessionEventCallback(SessionEventCallback callback) {
    if (!pimpl_) {
        throw WasapiException(ErrorCode::NotInitialized, "Device has been moved from");
    }
    if (pimpl_->running_.load(std::memory_order_acquire)) {
        throw WasapiException(ErrorCode::AlreadyInitialized,
            "Cannot change session event callback while running; call stop() first");
    }
    std::lock_guard<std::mutex> lock(pimpl_->sessionCallbackMutex_);
    pimpl_->sessionCallback_ = std::move(callback);
}

bool Device::isRunning() const noexcept {
    return pimpl_ && pimpl_->running_.load(std::memory_order_acquire);
}

bool Device::isStreamHealthy() const noexcept {
    return pimpl_ && pimpl_->streamHealthy_.load(std::memory_order_acquire);
}

DeviceInfo Device::deviceInfo() const {
    if (!pimpl_) {
        throw WasapiException(ErrorCode::NotInitialized, "Device has been moved from");
    }
    return pimpl_->deviceInfo_;
}

NegotiatedFormat Device::negotiatedFormat() const noexcept {
    return pimpl_ ? pimpl_->negotiation_.negotiated : NegotiatedFormat{};
}

AudioStreamFormat Device::streamFormat() const noexcept {
    return pimpl_ ? pimpl_->negotiation_.negotiated.stream : AudioStreamFormat{};
}

const DeviceConfig& Device::config() const noexcept {
    static const DeviceConfig kEmptyConfig{};
    return pimpl_ ? pimpl_->config_ : kEmptyConfig;
}

uint16_t Device::channelCount() const noexcept {
    return pimpl_ ? pimpl_->negotiation_.negotiated.stream.channelCount : 0;
}

uint32_t Device::sampleRateHz() const noexcept {
    return pimpl_ ? pimpl_->negotiation_.negotiated.stream.sampleRateHz : 0;
}

uint32_t Device::bufferFrames() const noexcept {
    return pimpl_ ? pimpl_->bufferFrames_ : 0;
}

LatencyInfo Device::getLatencyInfo() const noexcept {
    LatencyInfo info{};
    if (!pimpl_ || !pimpl_->audioClient_) {
        return info;
    }

    const uint32_t rate = pimpl_->negotiation_.negotiated.stream.sampleRateHz;
    if (rate == 0) {
        return info;
    }

    info.sampleRateHz       = rate;
    info.bufferFrames       = pimpl_->bufferFrames_;
    info.enginePeriodFrames = pimpl_->enginePeriodFrames_;
    info.bufferDurationMs   = (static_cast<double>(pimpl_->bufferFrames_) * 1000.0) / rate;
    info.devicePeriodMs     = (static_cast<double>(pimpl_->enginePeriodFrames_) * 1000.0) / rate;

    REFERENCE_TIME streamLatencyHns = 0;
    if (SUCCEEDED(pimpl_->audioClient_->GetStreamLatency(&streamLatencyHns))) {
        info.streamLatencyMs = static_cast<double>(streamLatencyHns) / 10'000.0;
    }

    UINT32 padding = 0;
    if (SUCCEEDED(pimpl_->audioClient_->GetCurrentPadding(&padding))) {
        info.currentPaddingFrames = padding;
        info.currentPaddingMs     = (static_cast<double>(padding) * 1000.0) / rate;
    }

    if (pimpl_->config_.shareMode == ShareMode::Exclusive) {
        // Exclusive event-driven mode double-buffers with period == bufferFrames_.
        info.estimatedTotalLatencyMs = info.streamLatencyMs + info.bufferDurationMs;
    } else {
        // Shared mode: stream latency covers audio engine pipeline; add active queued padding
        // (or engine period if stream hasn't started filling yet).
        const double queueMs =
            (info.currentPaddingFrames > 0) ? info.currentPaddingMs : info.devicePeriodMs;
        info.estimatedTotalLatencyMs = info.streamLatencyMs + queueMs;
    }

    return info;
}

StreamStatistics Device::getStatistics() const noexcept {
    StreamStatistics stats{};
    if (!pimpl_) {
        return stats;
    }

    stats.totalFramesProcessed = pimpl_->totalFramesProcessed_.load(std::memory_order_relaxed);
    stats.callbackCount        = pimpl_->callbackCount_.load(std::memory_order_relaxed);
    stats.underrunCount        = pimpl_->underrunCount_.load(std::memory_order_relaxed);
    stats.overrunCount         = pimpl_->overrunCount_.load(std::memory_order_relaxed);
    stats.timestampErrorCount  = pimpl_->timestampErrorCount_.load(std::memory_order_relaxed);
    stats.silentPacketCount    = pimpl_->silentPacketCount_.load(std::memory_order_relaxed);

    const double ticksToUs = 1'000'000.0 / static_cast<double>(pimpl_->qpcFrequency_);
    stats.lastCallbackDurationUs =
        static_cast<double>(pimpl_->lastCallbackTicks_.load(std::memory_order_relaxed)) * ticksToUs;
    stats.maxCallbackDurationUs =
        static_cast<double>(pimpl_->maxCallbackTicks_.load(std::memory_order_relaxed)) * ticksToUs;

    const uint32_t rate = pimpl_->negotiation_.negotiated.stream.sampleRateHz;
    if (rate > 0 && pimpl_->enginePeriodFrames_ > 0) {
        const double periodUs =
            (static_cast<double>(pimpl_->enginePeriodFrames_) * 1'000'000.0) / rate;
        stats.cpuLoadPercent = (stats.lastCallbackDurationUs / periodUs) * 100.0;
    }

    return stats;
}

void Device::resetStatistics() noexcept {
    if (pimpl_) {
        pimpl_->resetStats();
    }
}

AudioPosition Device::getPosition() const noexcept {
    AudioPosition pos{};
    if (!pimpl_ || !pimpl_->audioClock_) {
        return pos;
    }

    UINT64 frequency = 0;
    if (FAILED(pimpl_->audioClock_->GetFrequency(&frequency)) || frequency == 0) {
        return pos;
    }

    UINT64 position = 0;
    UINT64 qpc100ns = 0;
    if (FAILED(pimpl_->audioClock_->GetPosition(&position, &qpc100ns))) {
        return pos;
    }

    const uint32_t rate = pimpl_->negotiation_.negotiated.stream.sampleRateHz;
    pos.frames           = clockTicksToFrames(position, frequency, rate);
    pos.devicePosition   = position;
    pos.clockFrequency   = frequency;
    pos.qpcPosition100ns = qpc100ns;
    pos.seconds          = static_cast<double>(position) / static_cast<double>(frequency);
    return pos;
}

bool Device::supportsRateAdjustment() const noexcept {
    return pimpl_ && static_cast<bool>(pimpl_->clockAdjustment_);
}

void Device::setSampleRate(float sampleRateHz) {
    if (!pimpl_) {
        throw WasapiException(ErrorCode::NotInitialized, "Device has been moved from");
    }
    if (!pimpl_->clockAdjustment_) {
        throw WasapiException(ErrorCode::RateAdjustmentUnsupported,
            "IAudioClockAdjustment unavailable (enable enableRateAdjust in Shared Playback mode)");
    }
    if (!std::isfinite(sampleRateHz) ||
        sampleRateHz < static_cast<float>(kMinSampleRateHz) ||
        sampleRateHz > static_cast<float>(kMaxSampleRateHz))
    {
        throw WasapiException(ErrorCode::InvalidParameter,
            "Adjusted sample rate out of valid range");
    }
    const HRESULT hr = pimpl_->clockAdjustment_->SetSampleRate(sampleRateHz);
    if (FAILED(hr)) {
        throw WasapiException(ErrorCode::RateAdjustmentUnsupported,
            "IAudioClockAdjustment::SetSampleRate failed");
    }
}

void Device::setVolume(float level) {
    if (!pimpl_ || !pimpl_->simpleVolume_) {
        throw WasapiException(ErrorCode::NotInitialized, "Volume control not available");
    }
    if (!std::isfinite(level) || level < 0.0f || level > 1.0f) {
        throw WasapiException(ErrorCode::InvalidParameter,
            "Volume level must be finite and within [0.0, 1.0]");
    }
    const HRESULT hr = pimpl_->simpleVolume_->SetMasterVolume(level, nullptr);
    WASAPI_CHECK_HR(hr, "Failed to set volume");
}

float Device::getVolume() const {
    if (!pimpl_ || !pimpl_->simpleVolume_) {
        throw WasapiException(ErrorCode::NotInitialized, "Volume control not available");
    }
    float level = 0.0f;
    const HRESULT hr = pimpl_->simpleVolume_->GetMasterVolume(&level);
    WASAPI_CHECK_HR(hr, "Failed to get volume");
    return level;
}

void Device::setMuted(bool muted) {
    if (!pimpl_ || !pimpl_->simpleVolume_) {
        throw WasapiException(ErrorCode::NotInitialized, "Volume control not available");
    }
    const HRESULT hr = pimpl_->simpleVolume_->SetMute(muted ? TRUE : FALSE, nullptr);
    WASAPI_CHECK_HR(hr, "Failed to set mute state");
}

bool Device::isMuted() const {
    if (!pimpl_ || !pimpl_->simpleVolume_) {
        throw WasapiException(ErrorCode::NotInitialized, "Volume control not available");
    }
    BOOL muted = FALSE;
    const HRESULT hr = pimpl_->simpleVolume_->GetMute(&muted);
    WASAPI_CHECK_HR(hr, "Failed to get mute state");
    return muted != FALSE;
}

void Device::setChannelVolume(uint16_t channel, float level) {
    if (!pimpl_ || !pimpl_->streamVolume_) {
        throw WasapiException(ErrorCode::NotInitialized,
            "Per-channel volume control not available");
    }
    if (!std::isfinite(level) || level < 0.0f || level > 1.0f) {
        throw WasapiException(ErrorCode::InvalidParameter,
            "Channel volume level must be finite and within [0.0, 1.0]");
    }
    UINT32 count = 0;
    HRESULT hr = pimpl_->streamVolume_->GetChannelCount(&count);
    WASAPI_CHECK_HR(hr, "Failed to get channel count");
    if (channel >= count) {
        throw WasapiException(ErrorCode::InvalidParameter, "Channel index out of range");
    }
    hr = pimpl_->streamVolume_->SetChannelVolume(channel, level);
    WASAPI_CHECK_HR(hr, "Failed to set channel volume");
}

float Device::getChannelVolume(uint16_t channel) const {
    if (!pimpl_ || !pimpl_->streamVolume_) {
        throw WasapiException(ErrorCode::NotInitialized,
            "Per-channel volume control not available");
    }
    UINT32 count = 0;
    HRESULT hr = pimpl_->streamVolume_->GetChannelCount(&count);
    WASAPI_CHECK_HR(hr, "Failed to get channel count");
    if (channel >= count) {
        throw WasapiException(ErrorCode::InvalidParameter, "Channel index out of range");
    }
    float level = 0.0f;
    hr = pimpl_->streamVolume_->GetChannelVolume(channel, &level);
    WASAPI_CHECK_HR(hr, "Failed to get channel volume");
    return level;
}

float Device::getPeakLevel() const noexcept {
    if (!pimpl_ || !pimpl_->meterInfo_) {
        return 0.0f;
    }
    float peak = 0.0f;
    if (FAILED(pimpl_->meterInfo_->GetPeakValue(&peak))) {
        return 0.0f;
    }
    return peak;
}

} // namespace wasapi
