#include "mobile-hotspot.h"
#include "mobile-hotspot-confirmation.h"
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Networking.Connectivity.h>
#include <winrt/Windows.Networking.NetworkOperators.h>

namespace magic::system
{
using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::Networking::Connectivity;
using namespace winrt::Windows::Networking::NetworkOperators;

struct MobileHotspotProvider::Impl
{
    NetworkOperatorTetheringManager manager{nullptr};
    ConnectionProfile profile{nullptr};
    IAsyncOperation<NetworkOperatorTetheringOperationResult> operation{nullptr};
    int lastStatus = -1, lastError = 0;
    MobileHotspotConfirmation confirmation;
    MobileHotspotStateHistory history;

    void Complete()
    {
        if (!operation || operation.Status() == AsyncStatus::Started) return;
        try
        {
            // GetResults is used only after completion, never to block the pipe.
            lastStatus = static_cast<int>(operation.GetResults().Status());
            if (lastStatus != 0) confirmation.Reset();
        }
        catch (winrt::hresult_error const &e)
        {
            lastError = e.code().value;
            confirmation.Reset();
        }
        operation = nullptr;
    }

    JsonObject Read()
    {
        Complete();
        JsonObject result;
        std::wstring state = L"unknown", capability = L"api-unavailable";
        bool upstream = false, busy = bool(operation), canEnable = false, canDisable = false;
        int readError = 0;
        try
        {
            if (winrt::Windows::Foundation::Metadata::ApiInformation::IsTypePresent(
                    L"Windows.Networking.NetworkOperators.NetworkOperatorTetheringManager"))
            {
                // Keep the active manager so a lost uplink never prevents a
                // deliberate Stop. Rebind only an idle/off manager to Windows'
                // current upstream, not to an arbitrary adapter or saved SSID.
                auto observed = manager ? manager.TetheringOperationalState() : TetheringOperationalState::Unknown;
                if (!operation && observed != TetheringOperationalState::On && observed != TetheringOperationalState::InTransition)
                {
                    profile = NetworkInformation::GetInternetConnectionProfile();
                    manager = nullptr;
                }
                if (profile)
                {
                    upstream = profile.GetNetworkConnectivityLevel() == NetworkConnectivityLevel::InternetAccess;
                    auto cap = NetworkOperatorTetheringManager::GetTetheringCapabilityFromConnectionProfile(profile);
                    switch (cap)
                    {
                    case TetheringCapability::Enabled: capability = L"enabled"; break;
                    case TetheringCapability::DisabledByGroupPolicy: capability = L"policy"; break;
                    case TetheringCapability::DisabledByHardwareLimitation: capability = L"hardware"; break;
                    case TetheringCapability::DisabledByOperator: capability = L"operator"; break;
                    case TetheringCapability::DisabledBySku: capability = L"sku"; break;
                    case TetheringCapability::DisabledByRequiredAppNotInstalled: capability = L"dependency"; break;
                    case TetheringCapability::DisabledBySystemCapability: capability = L"permission"; break;
                    default: capability = L"unknown"; break;
                    }
                    if (!manager && cap == TetheringCapability::Enabled)
                        manager = NetworkOperatorTetheringManager::CreateFromConnectionProfile(profile);
                    if (manager)
                    {
                        observed = manager.TetheringOperationalState();
                        state = observed == TetheringOperationalState::On ? L"on" :
                                observed == TetheringOperationalState::Off ? L"off" :
                                observed == TetheringOperationalState::InTransition ? L"transition" : L"unknown";
                        busy = busy || observed == TetheringOperationalState::InTransition;
                        canEnable = !busy && state == L"off" && upstream && cap == TetheringCapability::Enabled;
                        canDisable = !busy && state == L"on";
                    }
                    if (cap == TetheringCapability::Enabled && !upstream) capability = L"no-upstream";
                }
                else capability = L"no-upstream";
            }
        }
        catch (winrt::hresult_error const &e)
        {
            readError = e.code().value;
            state = L"unknown";
            canEnable = canDisable = false;
            capability = e.code() == E_ACCESSDENIED ? L"permission" : L"unavailable";
        }
        // A later real state change supersedes stale operation failures.
        if (history.Changed(state, busy))
        {
            lastStatus = -1;
            lastError = 0;
            confirmation.Reset();
        }
        confirmation.Observe(GetTickCount64(), busy, state);
        Text(result, L"state", state);
        Text(result, L"capability", capability);
        Flag(result, L"upstream", upstream);
        Flag(result, L"busy", busy);
        Flag(result, L"canEnable", canEnable);
        Flag(result, L"canDisable", canDisable);
        Flag(result, L"confirming", confirmation.waiting);
        Flag(result, L"confirmationTimedOut", confirmation.timedOut);
        Flag(result, L"requestedEnabled", confirmation.requested);
        Number(result, L"operationStatus", lastStatus);
        Number(result, L"errorCode", readError ? readError : lastError);
        return result;
    }

    JsonObject Set(bool enabled)
    {
        auto before = Read(); // Revalidate at the command, not at the old tile.
        bool same = before.GetNamedString(L"state") == (enabled ? L"on" : L"off");
        bool allowed = before.GetNamedBoolean(enabled ? L"canEnable" : L"canDisable");
        if (before.GetNamedBoolean(L"busy") || (!same && !allowed))
        {
            Flag(before, L"accepted", false);
            return before;
        }
        if (same) { Flag(before, L"accepted", true); return before; }
        lastStatus = -1;
        lastError = 0;
        confirmation.Begin(enabled, GetTickCount64());
        try
        {
            // Use Windows' existing AP configuration. Do not call Configure*,
            // pre-emptively Stop, change radios or disable idle shutdown.
            operation = enabled ? manager.StartTetheringAsync() : manager.StopTetheringAsync();
        }
        catch (winrt::hresult_error const &e)
        {
            lastError = e.code().value;
            confirmation.Reset();
        }
        auto result = Read();
        Flag(result, L"accepted", lastError == 0 && lastStatus <= 0);
        return result;
    }
};

MobileHotspotProvider::MobileHotspotProvider() : impl(std::make_unique<Impl>()) {}
MobileHotspotProvider::~MobileHotspotProvider() = default;
JsonObject MobileHotspotProvider::Read() { return impl->Read(); }
JsonObject MobileHotspotProvider::Set(JsonObject const &args) { return impl->Set(args.GetNamedBoolean(L"enabled")); }
}
