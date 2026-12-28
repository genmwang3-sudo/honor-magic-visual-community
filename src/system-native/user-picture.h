#pragma once
#include "providers.h"
#include <winrt/Windows.System.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Security.Cryptography.h>
namespace magic::system {
// Read only the account associated with this application's user context. A
// denied capability returns unavailable; the host can use its local SID cache.
inline JsonObject ReadUserPicture(std::shared_ptr<ChangeState> const &state){
    JsonObject result;Flag(result,L"available",false);auto deadline=GetTickCount64()+400;
    try{
        auto user=winrt::Windows::System::User::GetDefault();if(!user)return result;
        auto image=Await(user.GetPictureAsync(winrt::Windows::System::UserPictureSize::Size208x208),state,deadline);if(!image)return result;
        auto stream=Await(image.OpenReadAsync(),state,deadline);auto size=stream.Size();if(!size||size>262144)return result;
        winrt::Windows::Storage::Streams::DataReader reader{stream};
        auto count=Await(reader.LoadAsync(static_cast<uint32_t>(size)),state,deadline);
        if(count!=size)return result;
        Text(result,L"base64",winrt::Windows::Security::Cryptography::CryptographicBuffer::EncodeToBase64String(reader.ReadBuffer(count)));
        Flag(result,L"available",true);reader.Close();
    }catch(winrt::hresult_error const &error){Number(result,L"errorCode",static_cast<uint32_t>(error.code().value));}
    catch(...){Number(result,L"errorCode",ERROR_NOT_SUPPORTED);}
    return result;
}
}
