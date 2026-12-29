#include "providers.h"
#include <cmath>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propvarutil.h>

namespace magic::system
{
namespace
{
// Core Audio echoes this identifier to distinguish changes made by our
// controls and captured volume keys from the Windows mixer and other applications.
constexpr GUID OutputFeedbackContext{0x50e8202e,0xd455,0x4dd8,{0x99,0xaa,0x09,0x81,0x13,0x7d,0x8e,0x31}};
void ApplyVolumeKey(IAudioEndpointVolume &volume, DWORD key)
{
    if (key == VK_VOLUME_MUTE) {
        BOOL muted = FALSE;
        winrt::check_hresult(volume.GetMute(&muted));
        winrt::check_hresult(volume.SetMute(!muted, &OutputFeedbackContext));
        return;
    }
    if (key == VK_VOLUME_UP)
        winrt::check_hresult(volume.VolumeStepUp(&OutputFeedbackContext));
    else if (key == VK_VOLUME_DOWN)
        winrt::check_hresult(volume.VolumeStepDown(&OutputFeedbackContext));
    else
        throw std::invalid_argument("Unsupported volume key");
    winrt::check_hresult(volume.SetMute(FALSE, &OutputFeedbackContext));
}
class AudioEvents final : public IMMNotificationClient, public IAudioEndpointVolumeCallback
{
    std::atomic<ULONG> references{1};

  public:
    EDataFlow deviceFlow = eRender;

  private:
  public:
    std::shared_ptr<ChangeState> state;
    std::atomic<bool> defaultChanged{true};
    std::atomic<bool> active{true};
    std::atomic<ULONGLONG> outputFeedbackAt{0};
    std::atomic<float> outputFeedbackVolume{0};
    std::atomic<bool> outputFeedbackMuted{false};
    void Notify()
    {
        if (active.load())
            state->Notify(2);
    }
    explicit AudioEvents(std::shared_ptr<ChangeState> s) : state(std::move(s))
    {
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **result) override
    {
        if (!result)
            return E_POINTER;
        *result = nullptr;
        if (id == __uuidof(IUnknown) || id == __uuidof(IMMNotificationClient))
            *result = static_cast<IMMNotificationClient *>(this);
        else if (id == __uuidof(IAudioEndpointVolumeCallback))
            *result = static_cast<IAudioEndpointVolumeCallback *>(this);
        else
            return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return ++references;
    }
    ULONG STDMETHODCALLTYPE Release() override
    {
        ULONG n = --references;
        if (!n)
            delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override
    {
        defaultChanged = true;
        Notify();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override
    {
        defaultChanged = true;
        Notify();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override
    {
        defaultChanged = true;
        Notify();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override
    {
        if (flow == deviceFlow && role == eMultimedia)
        {
            defaultChanged = true;
            Notify();
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, PROPERTYKEY) override
    {
        Notify();
        return S_OK;
    }
    void RecordFeedback(float volume, bool muted)
    {
        outputFeedbackAt.store(0);
        outputFeedbackVolume.store(volume);
        outputFeedbackMuted.store(muted);
        outputFeedbackAt.store(GetTickCount64());
    }
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA data) override
    {
        if (deviceFlow == eRender) {
            outputFeedbackAt.store(0);
            if (data && IsEqualGUID(data->guidEventContext, OutputFeedbackContext)) {
                RecordFeedback(data->fMasterVolume, data->bMuted != FALSE);
            }
        }
        Notify();
        return S_OK;
    }
};
std::wstring DeviceId(IMMDevice *device)
{
    LPWSTR text = nullptr;
    winrt::check_hresult(device->GetId(&text));
    std::wstring id = text;
    CoTaskMemFree(text);
    return id;
}
std::wstring DeviceName(IMMDevice *device)
{
    winrt::com_ptr<IPropertyStore> properties;
    if (FAILED(device->OpenPropertyStore(STGM_READ, properties.put())))
        return L"";
    PROPVARIANT value{};
    std::wstring result;
    if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR && value.pwszVal)
        result = value.pwszVal;
    PropVariantClear(&value);
    return result;
}
} // namespace
struct AudioProvider::Impl
{
    EDataFlow flow;
    mutable std::mutex gate;
    bool keyCapture = false;
    HRESULT keyError = S_OK;
    std::shared_ptr<ChangeState> state;
    winrt::com_ptr<IMMDeviceEnumerator> enumerator;
    winrt::com_ptr<IMMDevice> device;
    winrt::com_ptr<IAudioEndpointVolume> volume;
    winrt::com_ptr<AudioEvents> callback;
    bool canSelectDefault = AudioPolicyAvailable();
    bool subscribed = false, deviceRegistered = false, volumeRegistered = false;
    explicit Impl(std::shared_ptr<ChangeState> s, bool capture)
        : flow(capture ? eCapture : eRender), state(std::move(s))
    {
    }
    void ReleaseVolume()
    {
        if (flow == eRender) state->volumeKeys.SetEnabled(false);
        if (volumeRegistered && volume)
            volume->UnregisterControlChangeNotify(callback.get());
        volumeRegistered = false;
        if (callback) callback->outputFeedbackAt.store(0);
        volume = nullptr;
        device = nullptr;
    }
    void Stop()
    {
        keyCapture = false;
        if (callback)
            callback->active = false;
        ReleaseVolume();
        if (deviceRegistered && enumerator)
            enumerator->UnregisterEndpointNotificationCallback(callback.get());
        deviceRegistered = false;
        subscribed = false;
        enumerator = nullptr;
        callback = nullptr;
    }
    ~Impl()
    {
        Stop();
    }
    void Refresh()
    {
        if (!enumerator)
            winrt::check_hresult(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                                  __uuidof(IMMDeviceEnumerator), enumerator.put_void()));
        if (subscribed && !deviceRegistered)
        {
            if (!callback)
            {
                callback.attach(new AudioEvents(state));
                callback->deviceFlow = flow;
            }
            winrt::check_hresult(enumerator->RegisterEndpointNotificationCallback(callback.get()));
            deviceRegistered = true;
        }
        bool changed = callback && callback->defaultChanged.exchange(false);
        if (changed) keyError = S_OK;
        if (!volume || changed)
        {
            ReleaseVolume();
            HRESULT hr = enumerator->GetDefaultAudioEndpoint(flow, eMultimedia, device.put());
            if (hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND))
                return;
            winrt::check_hresult(hr);
            winrt::check_hresult(
                device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER, nullptr, volume.put_void()));
            if (subscribed)
            {
                winrt::check_hresult(volume->RegisterControlChangeNotify(callback.get()));
                volumeRegistered = true;
            }
        }
        if (flow == eRender)
            state->volumeKeys.SetEnabled(keyCapture && subscribed && volume && SUCCEEDED(keyError));
    }
    JsonObject Health() const
    {
        JsonObject o;
        Flag(o, L"subscribed", subscribed);
        Number(o, L"deviceCallbacks", deviceRegistered ? 1 : 0);
        Number(o, L"volumeCallbacks", volumeRegistered ? 1 : 0);
        Flag(o, L"keyCapture", keyCapture);
        Flag(o, L"keyCaptureReady", flow == eRender && state->volumeKeys.Enabled());
        Number(o, L"keyCaptureError", keyError);
        return o;
    }
    JsonObject Read()
    {
        Refresh();
        JsonObject o = Health();
        Flag(o, L"available", bool(volume));
        Flag(o, L"canSelectDefault", flow == eRender && canSelectDefault);
        if (volume)
        {
            float level = 0;
            BOOL muted = FALSE;
            winrt::check_hresult(volume->GetMasterVolumeLevelScalar(&level));
            winrt::check_hresult(volume->GetMute(&muted));
            Number(o, L"volume", level);
            Flag(o, L"muted", muted != FALSE);
            // Another application may have written while the device was read.
            // Publish the marker only when it still matches the reported state.
            if (auto tick = callback ? callback->outputFeedbackAt.load() : 0;
                tick && std::abs(callback->outputFeedbackVolume.load() - level) <= .001f &&
                callback->outputFeedbackMuted.load() == (muted != FALSE) &&
                callback->outputFeedbackAt.load() == tick) {
                JsonObject feedback;
                Text(feedback, L"key", std::to_wstring(tick));
                Number(feedback, L"timestampMs", static_cast<double>(tick));
                o.Insert(L"feedback", feedback);
            }
            Text(o, L"defaultDeviceId", DeviceId(device.get()));
            Text(o, L"defaultDeviceName", DeviceName(device.get()));
        }
        JsonArray rows;
        winrt::com_ptr<IMMDeviceCollection> devices;
        winrt::check_hresult(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, devices.put()));
        UINT count = 0;
        devices->GetCount(&count);
        for (UINT i = 0; i < std::min(count, 64u); i++)
        {
            winrt::com_ptr<IMMDevice> item;
            if (FAILED(devices->Item(i, item.put())))
                continue;
            JsonObject row;
            Text(row, L"id", DeviceId(item.get()));
            Text(row, L"name", DeviceName(item.get()));
            rows.Append(row);
        }
        o.Insert(L"devices", rows);
        return o;
    }
};
AudioProvider::AudioProvider(std::shared_ptr<ChangeState> state, bool capture)
    : impl(std::make_unique<Impl>(std::move(state), capture))
{
}
AudioProvider::~AudioProvider() = default;
JsonObject AudioProvider::Read()
{
    std::scoped_lock lock(impl->gate);
    try
    {
        auto result = impl->Read();
        if (!impl->subscribed)
            impl->Stop();
        return result;
    }
    catch (winrt::hresult_error const &error)
    {
        if (!impl->subscribed)
            impl->Stop();
        else if (error.code() == AUDCLNT_E_DEVICE_INVALIDATED)
            impl->ReleaseVolume();
        throw;
    }
    catch (...)
    {
        if (!impl->subscribed)
            impl->Stop();
        throw;
    }
}
JsonObject AudioProvider::Health() const
{
    std::scoped_lock lock(impl->gate);
    return impl->Health();
}
JsonObject AudioProvider::Subscribe(bool enabled)
{
    std::scoped_lock lock(impl->gate);
    if (!enabled)
        impl->Stop();
    else
    {
        impl->subscribed = true;
        try
        {
            impl->Refresh();
        }
        catch (winrt::hresult_error const &error)
        {
            if (impl->flow == eCapture && impl->deviceRegistered && error.code() == AUDCLNT_E_DEVICE_INVALIDATED)
            {
                impl->ReleaseVolume();
                return impl->Health();
            }
            impl->Stop();
            throw;
        }
        catch (...)
        {
            impl->Stop();
            throw;
        }
    }
    return impl->Health();
}
JsonObject AudioProvider::SetKeyCapture(bool enabled)
{
    std::scoped_lock lock(impl->gate);
    if (impl->flow != eRender || (enabled && !impl->subscribed))
        throw std::invalid_argument("Volume keys require the subscribed output provider");
    if (enabled) impl->Refresh();
    impl->keyCapture = enabled;
    impl->keyError = S_OK;
    impl->state->volumeKeys.SetEnabled(enabled && bool(impl->volume));
    return impl->Health();
}
void AudioProvider::ProcessKeys()
{
    auto batch = impl->state->volumeKeys.Take();
    if (!batch.count) return;
    std::scoped_lock lock(impl->gate);
    if (!impl->keyCapture || !impl->subscribed) return;
    try {
        impl->Refresh();
        if (!impl->volume) return;
        for (size_t index = 0; index < batch.count; ++index)
            ApplyVolumeKey(*impl->volume.get(), batch.keys[index]);
        float level = 0;
        BOOL muted = FALSE;
        winrt::check_hresult(impl->volume->GetMasterVolumeLevelScalar(&level));
        winrt::check_hresult(impl->volume->GetMute(&muted));
        // A successful key at the endpoint limit still owns fresh feedback.
        impl->callback->RecordFeedback(level, muted != FALSE);
    } catch (winrt::hresult_error const &error) {
        impl->keyError = error.code().value;
        impl->state->volumeKeys.SetEnabled(false);
    }
    impl->state->Notify(2);
}
JsonObject AudioProvider::Set(JsonObject const &request)
{
    std::scoped_lock lock(impl->gate);
    auto action = RequiredText(request, L"action", 32);
    if (action != L"set-volume" && action != L"set-mute")
        throw std::invalid_argument("Unsupported audio action");
    if (action == L"set-volume")
    {
        double level = request.GetNamedNumber(L"value");
        if (!std::isfinite(level) || level < 0 || level > 1)
            throw std::invalid_argument("Volume outside 0..1");
    }
    bool cleanup = !impl->subscribed;
    try
    {
        impl->Refresh();
        if (!impl->volume)
            throw std::invalid_argument("No active output device");
        auto expected = RequiredText(request, L"deviceId", 4096);
        if (expected != DeviceId(impl->device.get()))
            throw std::invalid_argument("Default audio device changed");
        auto context = impl->flow == eRender ? &OutputFeedbackContext : nullptr;
        if (action == L"set-volume")
            winrt::check_hresult(
                impl->volume->SetMasterVolumeLevelScalar(float(request.GetNamedNumber(L"value")), context));
        else
            winrt::check_hresult(impl->volume->SetMute(request.GetNamedBoolean(L"value"), context));
        JsonObject o;
        Flag(o, L"accepted", true);
        if (action == L"set-volume") { float actual=0; winrt::check_hresult(impl->volume->GetMasterVolumeLevelScalar(&actual)); Number(o,L"value",actual); BOOL muted=FALSE;winrt::check_hresult(impl->volume->GetMute(&muted));Flag(o,L"muted",muted!=FALSE); }
        if (cleanup)
            impl->Stop();
        return o;
    }
    catch (...)
    {
        if (cleanup)
            impl->Stop();
        throw;
    }
}
} // namespace magic::system
