/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Audio Device Enumeration Implementation
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include <wasapi/device_enumerator.h>
#include "com_initializer.h"
#include "format_negotiator.h"

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include <mutex>

using Microsoft::WRL::ComPtr;

namespace wasapi {

struct DeviceEnumerator::Impl {
    internal::ComInitializer    comInit_;
    ComPtr<IMMDeviceEnumerator> enumerator_;
    std::mutex                  mutex_;

    Impl() {
        const HRESULT hr = CoCreateInstance(
            __uuidof(MMDeviceEnumerator),
            nullptr,
            CLSCTX_ALL,
            IID_PPV_ARGS(&enumerator_));
        WASAPI_CHECK_HR(hr, "Failed to create IMMDeviceEnumerator");
    }

    [[nodiscard]] static EDataFlow toDataFlow(DeviceType type) noexcept {
        return (type == DeviceType::Capture) ? eCapture : eRender;
    }

    [[nodiscard]] static ERole toERole(DeviceRole role) noexcept {
        switch (role) {
            case DeviceRole::Multimedia:     return eMultimedia;
            case DeviceRole::Communications: return eCommunications;
            case DeviceRole::Console:
            default:                         return eConsole;
        }
    }

    [[nodiscard]] static DeviceState toDeviceState(DWORD state) noexcept {
        switch (state) {
            case DEVICE_STATE_ACTIVE:     return DeviceState::Active;
            case DEVICE_STATE_DISABLED:   return DeviceState::Disabled;
            case DEVICE_STATE_NOTPRESENT: return DeviceState::NotPresent;
            case DEVICE_STATE_UNPLUGGED:  return DeviceState::Unplugged;
            default:                      return DeviceState::NotPresent;
        }
    }

    [[nodiscard]] static std::wstring getDeviceName(IMMDevice* device) {
        ComPtr<IPropertyStore> props;
        if (FAILED(device->OpenPropertyStore(STGM_READ, &props))) {
            return L"Unknown Device";
        }
        PROPVARIANT varName;
        PropVariantInit(&varName);
        if (FAILED(props->GetValue(PKEY_Device_FriendlyName, &varName))) {
            return L"Unknown Device";
        }
        std::wstring name =
            (varName.vt == VT_LPWSTR && varName.pwszVal)
                ? std::wstring(varName.pwszVal)
                : L"Unknown Device";
        PropVariantClear(&varName);
        return name;
    }

    [[nodiscard]] static std::wstring getDeviceId(IMMDevice* device) {
        LPWSTR id = nullptr;
        if (FAILED(device->GetId(&id)) || !id) {
            return L"";
        }
        std::wstring result(id);
        CoTaskMemFree(id);
        return result;
    }

    [[nodiscard]] std::wstring getDefaultDeviceId(EDataFlow flow, ERole role) const noexcept {
        ComPtr<IMMDevice> defaultDev;
        if (SUCCEEDED(enumerator_->GetDefaultAudioEndpoint(flow, role, &defaultDev)) && defaultDev) {
            return getDeviceId(defaultDev.Get());
        }
        return L"";
    }

    [[nodiscard]] ComPtr<IMMDevice> acquireDevice(
        const std::wstring& deviceId, DeviceType type, DeviceRole role) const
    {
        ComPtr<IMMDevice> device;
        HRESULT hr = E_FAIL;
        if (deviceId == L"default") {
            hr = enumerator_->GetDefaultAudioEndpoint(
                toDataFlow(type), toERole(role), &device);
        } else {
            hr = enumerator_->GetDevice(deviceId.c_str(), &device);
        }
        WASAPI_CHECK_HR(hr, "Failed to acquire audio endpoint");
        return device;
    }
};

DeviceEnumerator::DeviceEnumerator()
    : pimpl_(std::make_unique<Impl>())
{}

DeviceEnumerator::~DeviceEnumerator() = default;
DeviceEnumerator::DeviceEnumerator(DeviceEnumerator&&) noexcept = default;
DeviceEnumerator& DeviceEnumerator::operator=(DeviceEnumerator&&) noexcept = default;

std::vector<DeviceInfo> DeviceEnumerator::enumerateDevices(DeviceType type, DeviceRole role) {
    if (!pimpl_) {
        throw WasapiException(ErrorCode::NotInitialized, "DeviceEnumerator has been moved from");
    }
    std::lock_guard<std::mutex> lock(pimpl_->mutex_);

    const EDataFlow flow = Impl::toDataFlow(type);
    const ERole     erole = Impl::toERole(role);

    ComPtr<IMMDeviceCollection> collection;
    HRESULT hr = pimpl_->enumerator_->EnumAudioEndpoints(
        flow, DEVICE_STATE_ACTIVE, &collection);
    WASAPI_CHECK_HR(hr, "Failed to enumerate audio endpoints");

    UINT count = 0;
    hr = collection->GetCount(&count);
    WASAPI_CHECK_HR(hr, "Failed to get audio endpoint count");

    const std::wstring defaultId = pimpl_->getDefaultDeviceId(flow, erole);

    std::vector<DeviceInfo> devices;
    devices.reserve(count);

    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        if (FAILED(collection->Item(i, &device)) || !device) {
            continue;
        }

        DWORD rawState = DEVICE_STATE_ACTIVE;
        device->GetState(&rawState);

        DeviceInfo info;
        info.id        = Impl::getDeviceId(device.Get());
        info.name      = Impl::getDeviceName(device.Get());
        info.type      = type;
        info.role      = role;
        info.state     = Impl::toDeviceState(rawState);
        info.isDefault = (!defaultId.empty() && info.id == defaultId);
        devices.push_back(std::move(info));
    }

    return devices;
}

DeviceInfo DeviceEnumerator::getDefaultDevice(DeviceType type, DeviceRole role) {
    if (!pimpl_) {
        throw WasapiException(ErrorCode::NotInitialized, "DeviceEnumerator has been moved from");
    }
    std::lock_guard<std::mutex> lock(pimpl_->mutex_);

    ComPtr<IMMDevice> device;
    const HRESULT hr = pimpl_->enumerator_->GetDefaultAudioEndpoint(
        Impl::toDataFlow(type), Impl::toERole(role), &device);
    WASAPI_CHECK_HR(hr, "Failed to get default audio endpoint");

    DWORD rawState = DEVICE_STATE_ACTIVE;
    device->GetState(&rawState);

    DeviceInfo info;
    info.id        = Impl::getDeviceId(device.Get());
    info.name      = Impl::getDeviceName(device.Get());
    info.type      = type;
    info.role      = role;
    info.state     = Impl::toDeviceState(rawState);
    info.isDefault = true;
    return info;
}

DeviceInfo DeviceEnumerator::getDeviceById(const std::wstring& deviceId, DeviceRole role) {
    if (!pimpl_) {
        throw WasapiException(ErrorCode::NotInitialized, "DeviceEnumerator has been moved from");
    }
    std::lock_guard<std::mutex> lock(pimpl_->mutex_);

    ComPtr<IMMDevice> device;
    HRESULT hr = pimpl_->enumerator_->GetDevice(deviceId.c_str(), &device);
    WASAPI_CHECK_HR(hr, "Failed to get audio endpoint by ID");

    DWORD rawState = 0;
    hr = device->GetState(&rawState);
    if (FAILED(hr) || rawState != DEVICE_STATE_ACTIVE) {
        throw WasapiException(ErrorCode::DeviceNotFound, "Audio endpoint is not active");
    }

    EDataFlow dataFlow = eRender;
    ComPtr<IMMEndpoint> endpoint;
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&endpoint))) && endpoint) {
        endpoint->GetDataFlow(&dataFlow);
    }

    const DeviceType resolvedType =
        (dataFlow == eCapture) ? DeviceType::Capture : DeviceType::Playback;
    const std::wstring defaultId = pimpl_->getDefaultDeviceId(dataFlow, Impl::toERole(role));

    DeviceInfo info;
    info.id        = Impl::getDeviceId(device.Get());
    info.name      = Impl::getDeviceName(device.Get());
    info.type      = resolvedType;
    info.role      = role;
    info.state     = Impl::toDeviceState(rawState);
    info.isDefault = (!defaultId.empty() && info.id == defaultId);
    return info;
}

bool DeviceEnumerator::deviceExists(const std::wstring& deviceId) noexcept {
    if (!pimpl_) {
        return false;
    }
    try {
        std::lock_guard<std::mutex> lock(pimpl_->mutex_);
        ComPtr<IMMDevice> device;
        if (FAILED(pimpl_->enumerator_->GetDevice(deviceId.c_str(), &device)) || !device) {
            return false;
        }
        DWORD state = 0;
        return SUCCEEDED(device->GetState(&state)) && state == DEVICE_STATE_ACTIVE;
    } catch (...) {
        return false;
    }
}

DeviceCapabilities DeviceEnumerator::getDeviceCapabilities(
    const std::wstring& deviceId,
    DeviceType type,
    DeviceRole role)
{
    if (!pimpl_) {
        throw WasapiException(ErrorCode::NotInitialized, "DeviceEnumerator has been moved from");
    }
    std::lock_guard<std::mutex> lock(pimpl_->mutex_);

    ComPtr<IMMDevice> device = pimpl_->acquireDevice(deviceId, type, role);

    ComPtr<IAudioClient3> client;
    HRESULT hr = device->Activate(
        __uuidof(IAudioClient3),
        CLSCTX_ALL,
        nullptr,
        reinterpret_cast<void**>(client.GetAddressOf()));
    WASAPI_CHECK_HR(hr, "Failed to activate IAudioClient3 for capability query");

    DeviceCapabilities caps;
    caps.mixFormat = internal::FormatNegotiator::getMixFormat(client);

    REFERENCE_TIME defaultPeriod = 0;
    REFERENCE_TIME minPeriod     = 0;
    if (SUCCEEDED(client->GetDevicePeriod(&defaultPeriod, &minPeriod))) {
        caps.defaultPeriod100ns = static_cast<uint32_t>(defaultPeriod);
        caps.minimumPeriod100ns = static_cast<uint32_t>(minPeriod);
    }

    const WAVEFORMATEXTENSIBLE wfex =
        internal::FormatNegotiator::toWaveFormatExtensible(caps.mixFormat);

    UINT32 sharedDef = 0;
    UINT32 sharedFund = 0;
    UINT32 sharedMin = 0;
    UINT32 sharedMax = 0;
    if (SUCCEEDED(client->GetSharedModeEnginePeriod(
            &wfex.Format, &sharedDef, &sharedFund, &sharedMin, &sharedMax)))
    {
        caps.sharedDefaultPeriodFrames     = sharedDef;
        caps.sharedFundamentalPeriodFrames = sharedFund;
        caps.sharedMinPeriodFrames         = sharedMin;
        caps.sharedMaxPeriodFrames         = sharedMax;
        caps.supportsLowLatencyShared      = (sharedMin > 0 && sharedMin < sharedDef);
    }

    return caps;
}

bool DeviceEnumerator::isFormatSupported(
    const std::wstring& deviceId,
    DeviceType type,
    ShareMode shareMode,
    const AudioStreamFormat& format,
    DeviceRole role)
{
    if (!format.isValid()) {
        return false;
    }
    if (type == DeviceType::Loopback && shareMode == ShareMode::Exclusive) {
        return false;
    }

    if (!pimpl_) {
        throw WasapiException(ErrorCode::NotInitialized, "DeviceEnumerator has been moved from");
    }
    std::lock_guard<std::mutex> lock(pimpl_->mutex_);

    ComPtr<IMMDevice> device = pimpl_->acquireDevice(deviceId, type, role);

    ComPtr<IAudioClient3> client;
    const HRESULT hr = device->Activate(
        __uuidof(IAudioClient3),
        CLSCTX_ALL,
        nullptr,
        reinterpret_cast<void**>(client.GetAddressOf()));
    WASAPI_CHECK_HR(hr, "Failed to activate IAudioClient3 for format probe");

    const FormatProbeResult probe =
        internal::FormatNegotiator::probeFormat(client, format, shareMode);
    return probe.status == FormatSupportStatus::Supported;
}

} // namespace wasapi
