#include <windows.h>
#include <appmodel.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.UI.Notifications.h>
#include <winrt/Windows.UI.Notifications.Management.h>
#include <cstdio>

int wmain() {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    UINT32 length = 0;
    const auto identity = GetCurrentPackageFamilyName(&length, nullptr);
    int access = -1, startupState = -1, count = -1;
    HRESULT notificationResult = S_OK, startupResult = S_OK, listResult = E_PENDING, watchResult = E_PENDING;
    try {
        using namespace winrt::Windows::UI::Notifications::Management;
        auto listener = UserNotificationListener::Current();
        access = static_cast<int>(listener.GetAccessStatus());
        if (access == static_cast<int>(UserNotificationListenerAccessStatus::Allowed)) {
            try {
                count = static_cast<int>(listener.GetNotificationsAsync(
                    winrt::Windows::UI::Notifications::NotificationKinds::Toast).get().Size());
                listResult = S_OK;
            } catch (winrt::hresult_error const &error) { listResult = error.code(); }
            try {
                auto watch = listener.NotificationChanged(winrt::auto_revoke, [](auto const &, auto const &) {});
                watch.revoke();
                watchResult = S_OK;
            } catch (winrt::hresult_error const &error) { watchResult = error.code(); }
        }
    } catch (winrt::hresult_error const &error) {
        notificationResult = error.code();
    }
    try {
        using namespace winrt::Windows::ApplicationModel;
        startupState = static_cast<int>(StartupTask::GetAsync(L"MagicCommunityStartup").get().State());
    } catch (winrt::hresult_error const &error) {
        startupResult = error.code();
    }
    std::printf("{\"packageIdentityStatus\":%ld,\"notificationAccessEnum\":%d,"
                "\"notificationHresult\":\"0x%08lX\",\"startupStateEnum\":%d,"
                "\"startupHresult\":\"0x%08lX\",\"listHresult\":\"0x%08lX\","
                "\"listCount\":%d,\"subscriptionHresult\":\"0x%08lX\",\"consentRequested\":false,"
                "\"notificationContentsRead\":false,\"systemSettingsChanged\":false}\n",
                identity, access, static_cast<unsigned long>(notificationResult),
                startupState, static_cast<unsigned long>(startupResult), static_cast<unsigned long>(listResult),
                count, static_cast<unsigned long>(watchResult));
    return 0;
}
