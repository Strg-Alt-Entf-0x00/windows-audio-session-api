/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Hot-Plug & Audio Endpoint Change Watcher Implementation
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include <wasapi/device_watcher.h>
#include "com_initializer.h"
#include "wasapi_log.h"

#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <atomic>
#include <mutex>

using Microsoft::WRL::ComPtr;

namespace wasapi {

namespace {

[[nodiscard]] DeviceRole toDeviceRole(ERole role) noexcept {
    switch (role) {
        case eMultimedia:     return DeviceRole::Multimedia;
        case eCommunications: return DeviceRole::Communications;
        case eConsole:
        default:              return DeviceRole::Console;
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

[[nodiscard]] DeviceType resolveDeviceType(
    IMMDeviceEnumerator* enumerator, LPCWSTR deviceId) noexcept
{
    if (!enumerator || !deviceId) {
        return DeviceType::Playback;
    }
    ComPtr<IMMDevice> device;
    if (FAILED(enumerator->GetDevice(deviceId, &device)) || !device) {
        return DeviceType::Playback;
    }
    ComPtr<IMMEndpoint> endpoint;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&endpoint))) || !endpoint) {
        return DeviceType::Playback;
    }
    EDataFlow flow = eRender;
    if (SUCCEEDED(endpoint->GetDataFlow(&flow)) && flow == eCapture) {
        return DeviceType::Capture;
    }
    return DeviceType::Playback;
}

} // namespace

// ---------------------------------------------------------------------------
// Thread-safe COM implementation of IMMNotificationClient
// ---------------------------------------------------------------------------

class DeviceNotificationClient
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IMMNotificationClient>
{
public:
    void configure(ComPtr<IMMDeviceEnumerator> enumerator, DeviceChangeCallback cb) noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        enumerator_ = std::move(enumerator);
        callback_   = std::move(cb);
        active_.store(true, std::memory_order_release);
    }

    void deactivate() noexcept {
        active_.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> lock(mutex_);
        callback_ = nullptr;
        enumerator_.Reset();
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(
        LPCWSTR deviceId, DWORD newState) noexcept override
    {
        if (!active_.load(std::memory_order_acquire)) return S_OK;

        DeviceChangeInfo info;
        info.deviceId     = deviceId ? deviceId : L"";
        info.event        = DeviceEvent::StateChanged;
        info.affectedType = queryType(deviceId);
        info.newState     = toDeviceState(newState);
        info.isDefault    = false;
        dispatch(info);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR deviceId) noexcept override {
        if (!active_.load(std::memory_order_acquire)) return S_OK;

        DeviceChangeInfo info;
        info.deviceId     = deviceId ? deviceId : L"";
        info.event        = DeviceEvent::Added;
        info.affectedType = queryType(deviceId);
        info.newState     = DeviceState::Active;
        info.isDefault    = false;
        dispatch(info);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR deviceId) noexcept override {
        if (!active_.load(std::memory_order_acquire)) return S_OK;

        DeviceChangeInfo info;
        info.deviceId     = deviceId ? deviceId : L"";
        info.event        = DeviceEvent::Removed;
        info.affectedType = queryType(deviceId);
        info.newState     = DeviceState::NotPresent;
        info.isDefault    = false;
        dispatch(info);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(
        EDataFlow flow, ERole role, LPCWSTR deviceId) noexcept override
    {
        if (!active_.load(std::memory_order_acquire)) return S_OK;

        DeviceChangeInfo info;
        info.deviceId     = deviceId ? deviceId : L"";
        info.event        = DeviceEvent::DefaultChanged;
        info.affectedType = (flow == eCapture) ? DeviceType::Capture : DeviceType::Playback;
        info.affectedRole = toDeviceRole(role);
        info.newState     = DeviceState::Active;
        info.isDefault    = true;
        dispatch(info);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(
        LPCWSTR /*deviceId*/, const PROPERTYKEY /*key*/) noexcept override
    {
        return S_OK;
    }

private:
    DeviceType queryType(LPCWSTR deviceId) noexcept {
        ComPtr<IMMDeviceEnumerator> enumCopy;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            enumCopy = enumerator_;
        }
        return resolveDeviceType(enumCopy.Get(), deviceId);
    }

    void dispatch(const DeviceChangeInfo& info) noexcept {
        DeviceChangeCallback cbCopy;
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

    std::atomic<bool>           active_{false};
    std::mutex                  mutex_;
    ComPtr<IMMDeviceEnumerator> enumerator_;
    DeviceChangeCallback        callback_;
};

// ---------------------------------------------------------------------------
// DeviceWatcher PIMPL
// ---------------------------------------------------------------------------

struct DeviceWatcher::Impl {
    internal::ComInitializer         comInit_;
    ComPtr<IMMDeviceEnumerator>      enumerator_;
    ComPtr<DeviceNotificationClient> notifier_;
    DeviceChangeCallback             callback_;
    std::mutex                       lifecycleMutex_;
    std::atomic<bool>                watching_{false};

    explicit Impl(DeviceChangeCallback callback)
        : callback_(std::move(callback))
    {
        const HRESULT hr = CoCreateInstance(
            __uuidof(MMDeviceEnumerator),
            nullptr,
            CLSCTX_ALL,
            IID_PPV_ARGS(&enumerator_));
        WASAPI_CHECK_HR(hr, "DeviceWatcher: Failed to create IMMDeviceEnumerator");
    }

    ~Impl() {
        stopInternal();
    }

    void startInternal() {
        std::lock_guard<std::mutex> lock(lifecycleMutex_);
        if (watching_.load(std::memory_order_acquire)) {
            return;
        }

        notifier_ = Microsoft::WRL::Make<DeviceNotificationClient>();
        if (!notifier_) {
            throw WasapiException(ErrorCode::AllocationFailed,
                "DeviceWatcher: Failed to allocate DeviceNotificationClient");
        }
        notifier_->configure(enumerator_, callback_);

        const HRESULT hr = enumerator_->RegisterEndpointNotificationCallback(notifier_.Get());
        if (FAILED(hr)) {
            notifier_->deactivate();
            notifier_.Reset();
            throw WasapiException(hr, "DeviceWatcher: Failed to register endpoint notification");
        }

        watching_.store(true, std::memory_order_release);
        WASAPI_LOG_INFO("DeviceWatcher: started monitoring audio endpoints");
    }

    void stopInternal() noexcept {
        std::lock_guard<std::mutex> lock(lifecycleMutex_);
        if (!watching_.exchange(false, std::memory_order_acq_rel)) {
            return;
        }
        if (notifier_) {
            notifier_->deactivate();
        }
        if (enumerator_ && notifier_) {
            enumerator_->UnregisterEndpointNotificationCallback(notifier_.Get());
        }
        notifier_.Reset();
        WASAPI_LOG_INFO("DeviceWatcher: stopped");
    }
};

DeviceWatcher::DeviceWatcher(DeviceChangeCallback callback)
    : pimpl_(std::make_unique<Impl>(std::move(callback)))
{
    pimpl_->startInternal();
}

DeviceWatcher::~DeviceWatcher() = default;
DeviceWatcher::DeviceWatcher(DeviceWatcher&&) noexcept = default;
DeviceWatcher& DeviceWatcher::operator=(DeviceWatcher&&) noexcept = default;

void DeviceWatcher::stop() noexcept {
    if (pimpl_) pimpl_->stopInternal();
}

void DeviceWatcher::start() {
    if (!pimpl_) {
        throw WasapiException(ErrorCode::NotInitialized, "DeviceWatcher has been moved from");
    }
    pimpl_->startInternal();
}

bool DeviceWatcher::isWatching() const noexcept {
    return pimpl_ && pimpl_->watching_.load(std::memory_order_acquire);
}

} // namespace wasapi
