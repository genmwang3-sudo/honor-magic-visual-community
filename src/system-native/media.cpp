#include "providers.h"
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Security.Cryptography.h>
namespace magic::system
{
using namespace winrt::Windows::Media::Control;
using Session = GlobalSystemMediaTransportControlsSession;
using Manager = GlobalSystemMediaTransportControlsSessionManager;
using MediaType = winrt::Windows::Media::MediaPlaybackType;
using namespace winrt::Windows::Graphics::Imaging;
using namespace winrt::Windows::Storage::Streams;
namespace
{
std::wstring NewMediaId()
{
    GUID id{};
    winrt::check_hresult(CoCreateGuid(&id));
    wchar_t text[40]{};
    StringFromGUID2(id, text, 40);
    return L"media:" + std::wstring(text);
}
std::wstring Short(winrt::hstring const &text)
{
    return std::wstring(text).substr(0, 512);
}
bool AppendPlayback(JsonObject const &row, Session const &session)
{
    auto playback = session.GetPlaybackInfo();
    if (!playback)
        return false;

    Number(row, L"status", int(playback.PlaybackStatus()));
    auto rate = playback.PlaybackRate();
    Number(row, L"playbackRate", rate ? rate.Value() : 1.0);
    auto controls = playback.Controls();
    Flag(row, L"canPlay", controls && controls.IsPlayEnabled());
    Flag(row, L"canPause", controls && controls.IsPauseEnabled());
    Flag(row, L"canNext", controls && controls.IsNextEnabled());
    Flag(row, L"canPrevious", controls && controls.IsPreviousEnabled());

    auto timeline = session.GetTimelineProperties();
    double position = 0, updated = 0, seekMin = 0, seekMax = 0, duration = 0;
    bool canSeek = false;
    if (timeline)
    {
        auto start = timeline.StartTime();
        auto minimum = timeline.MinSeekTime();
        auto maximum = timeline.MaxSeekTime();
        position = double((timeline.Position() - start).count()) / 10000.0;
        updated = double(timeline.LastUpdatedTime().time_since_epoch().count()) / 10000.0 - 11644473600000.0;
        seekMin = std::max(0., double((minimum - start).count()) / 10000.0);
        seekMax = std::max(0., double((maximum - start).count()) / 10000.0);
        duration = double((timeline.EndTime() - start).count()) / 10000.0;
        canSeek = controls && controls.IsPlaybackPositionEnabled() && maximum > minimum;
    }
    Number(row, L"positionMs", position);
    Number(row, L"positionUpdatedUnixMs", updated);
    Number(row, L"seekMinMs", seekMin);
    Number(row, L"seekMaxMs", seekMax);
    Number(row, L"durationMs", duration);
    Flag(row, L"canSeek", canSeek);
    return true;
}

constexpr uint64_t ArtworkPayloadLimit = 256 * 1024;
constexpr uint64_t ArtworkInputLimit = 8 * 1024 * 1024;
constexpr uint64_t ArtworkPixelLimit = 16 * 1024 * 1024;
constexpr uint32_t ArtworkSide = 384;

IRandomAccessStream ArtworkStream(IRandomAccessStream const &source, std::shared_ptr<ChangeState> const &state,
                                 ULONGLONG deadline)
{
    if (!source.Size() || source.Size() > ArtworkInputLimit)
        return nullptr;
    auto decoder = Await(BitmapDecoder::CreateAsync(source), state, deadline);
    uint32_t width = decoder.PixelWidth(), height = decoder.PixelHeight();
    if (!width || !height || width > 8192 || height > 8192 || uint64_t(width) * height > ArtworkPixelLimit)
        return nullptr;
    if (source.Size() <= ArtworkPayloadLimit && std::max(width, height) <= 2048)
        return source;

    auto side = std::max(width, height);
    width = std::max(1u, uint32_t(uint64_t(width) * ArtworkSide / side));
    height = std::max(1u, uint32_t(uint64_t(height) * ArtworkSide / side));
    BitmapTransform transform;
    transform.ScaledWidth(width);
    transform.ScaledHeight(height);
    transform.InterpolationMode(BitmapInterpolationMode::Fant);
    auto pixels = Await(decoder.GetPixelDataAsync(BitmapPixelFormat::Bgra8, BitmapAlphaMode::Ignore, transform,
                        ExifOrientationMode::IgnoreExifOrientation, ColorManagementMode::DoNotColorManage), state, deadline);
    InMemoryRandomAccessStream output;
    auto encoder = Await(BitmapEncoder::CreateAsync(BitmapEncoder::JpegEncoderId(), output), state, deadline);
    auto buffer = pixels.DetachPixelData();
    encoder.SetPixelData(BitmapPixelFormat::Bgra8, BitmapAlphaMode::Ignore, width, height, 96, 96, buffer);
    Await(encoder.FlushAsync(), state, deadline);
    return output.Size() && output.Size() <= ArtworkPayloadLimit ? output : IRandomAccessStream{nullptr};
}

struct SessionRegistration
{
    std::wstring id;
    Session session{nullptr};
    std::shared_ptr<std::atomic<uint64_t>> track=std::make_shared<std::atomic<uint64_t>>(1);
    Session::MediaPropertiesChanged_revoker metadata;
    Session::PlaybackInfoChanged_revoker playback;
    Session::TimelinePropertiesChanged_revoker timeline;
};
} // namespace
struct MediaProvider::Impl
{
    std::shared_ptr<ChangeState> state;
    Manager manager{nullptr};
    bool subscribed = false;
    std::shared_ptr<std::atomic<bool>> active = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<bool>> dirty = std::make_shared<std::atomic<bool>>(true);
    Manager::SessionsChanged_revoker sessionsChanged;
    Manager::CurrentSessionChanged_revoker currentChanged;
    std::vector<SessionRegistration> sessions;
    explicit Impl(std::shared_ptr<ChangeState> s) : state(std::move(s))
    {
    }
    void Stop()
    {
        *active = false;
        sessions.clear();
        sessionsChanged.revoke();
        currentChanged.revoke();
        manager = nullptr;
        subscribed = false;
        *dirty = true;
    }
    ~Impl()
    {
        Stop();
    }
    void Prepare(ULONGLONG deadline)
    {
        if (!manager)
            manager = Await(Manager::RequestAsync(), state, deadline);
        if (!manager)
            throw std::runtime_error("Windows media session manager unavailable");
        if (subscribed && !sessionsChanged)
        {
            auto signal = state;
            auto invalid = dirty;
            auto live = active;
            sessionsChanged =
                manager.SessionsChanged(winrt::auto_revoke, [signal, invalid, live](auto const &, auto const &) {
                    if (!*live)
                        return;
                    *invalid = true;
                    signal->Notify(4);
                });
            currentChanged =
                manager.CurrentSessionChanged(winrt::auto_revoke, [signal, live](auto const &, auto const &) {
                    if (*live)
                        signal->Notify(4);
                });
        }
        if (!subscribed || dirty->exchange(false))
        {
            auto old = std::move(sessions);
            sessions.clear();
            auto available = manager.GetSessions();
            if (!available)
            {
                *dirty = true;
                return;
            }
            for (auto const &session : available)
            {
                if (sessions.size() >= 32)
                    break;
                if (!session)
                    continue;
                SessionRegistration row;
                row.session = session;
                auto prior = std::find_if(old.begin(), old.end(), [&](auto const &item) {
                    return winrt::get_abi(item.session) == winrt::get_abi(session);
                });
                row.id = prior == old.end() ? NewMediaId() : prior->id;if(prior!=old.end())row.track=prior->track;
                if (subscribed)
                {
                    auto signal = state;
                    auto live = active;auto track=row.track;
                    row.metadata =
                        session.MediaPropertiesChanged(winrt::auto_revoke, [signal, live,track](auto const &, auto const &) {
                            if (*live){track->fetch_add(1);signal->Notify(4);}
                        });
                    row.playback =
                        session.PlaybackInfoChanged(winrt::auto_revoke, [signal, live](auto const &, auto const &) {
                            if (*live)
                                signal->Notify(4);
                        });
                    row.timeline = session.TimelinePropertiesChanged(winrt::auto_revoke,
                                                                     [signal, live](auto const &, auto const &) {
                                                                         if (*live)
                                                                             signal->Notify(4);
                                                                     });
                }
                sessions.push_back(std::move(row));
            }
        }
    }
    Session Resolve(std::wstring const &id)
    {
        auto found = std::find_if(sessions.begin(), sessions.end(), [&](auto const &item) { return item.id == id; });
        if (found == sessions.end())
            throw std::invalid_argument("Media session expired");
        return found->session;
    }
    JsonObject Health() const
    {
        JsonObject result;
        Flag(result, L"subscribed", subscribed);
        Number(result, L"cachedSessions", double(sessions.size()));
        Number(result, L"managerCallbacks", sessionsChanged ? 2 : 0);
        Number(result, L"sessionCallbacks", subscribed ? double(sessions.size() * 3) : 0);
        return result;
    }
};
MediaProvider::MediaProvider(std::shared_ptr<ChangeState> state) : impl(std::make_unique<Impl>(std::move(state)))
{
}
MediaProvider::~MediaProvider() = default;
JsonObject MediaProvider::Health() const
{
    return impl->Health();
}
JsonObject MediaProvider::Subscribe(bool enabled)
{
    if (!enabled)
        impl->Stop();
    else
    {
        if (!impl->subscribed)
            impl->active = std::make_shared<std::atomic<bool>>(true);
        impl->subscribed = true;
        try
        {
            impl->Prepare(GetTickCount64() + 4000);
        }
        catch (...)
        {
            impl->Stop();
            throw;
        }
    }
    return impl->Health();
}
JsonObject MediaProvider::Read()
{
    ULONGLONG deadline = GetTickCount64() + 4000;
    impl->Prepare(deadline);
    JsonObject result = impl->Health();
    JsonArray rows;
    auto current = impl->manager.GetCurrentSession();
    for (auto const &item : impl->sessions)
    {
        JsonObject row;
        const auto track = item.track->load();
        Text(row, L"id", item.id);Text(row,L"trackId",item.id+L":"+std::to_wstring(track));
        Text(row, L"appId", Short(item.session.SourceAppUserModelId()));
        Flag(row, L"current", current && winrt::get_abi(current) == winrt::get_abi(item.session));
        auto properties = Await(item.session.TryGetMediaPropertiesAsync(), impl->state, deadline);
        Text(row, L"title", properties ? Short(properties.Title()) : L"");
        Text(row, L"artist", properties ? Short(properties.Artist()) : L"");
        Text(row, L"album", properties ? Short(properties.AlbumTitle()) : L"");
        Text(row, L"albumArtist", properties ? Short(properties.AlbumArtist()) : L"");
        Flag(row, L"hasArtwork", properties && bool(properties.Thumbnail()));
        auto type = properties ? properties.PlaybackType() : nullptr;
        Text(row, L"playbackType", type && type.Value() == MediaType::Music ? L"music" :
                                  type && type.Value() == MediaType::Video ? L"video" :
                                  type && type.Value() == MediaType::Image ? L"image" : L"unknown");
        // A departing Windows media session can still be enumerated without playback info.
        if (AppendPlayback(row, item.session) && track == item.track->load())
            rows.Append(row);
    }
    Flag(result, L"available", true);
    result.Insert(L"sessions", rows);
    return result;
}
JsonObject MediaProvider::Command(JsonObject const &args)
{
    auto action = RequiredText(args, L"action", 32);
    if (action != L"play" && action != L"pause" && action != L"toggle" && action != L"next" && action != L"previous" && action != L"seek")
        throw std::invalid_argument("Unsupported media action");
    auto identity=RequiredText(args,L"sessionId",128);auto session=impl->Resolve(identity);
    auto offered=std::find_if(impl->sessions.begin(),impl->sessions.end(),[&](auto const &item){return item.id==identity;});
    auto version=args.TryLookup(L"trackId");if(version){if(version.ValueType()!=JsonValueType::String||std::wstring(version.GetString())!=identity+L":"+std::to_wstring(offered->track->load()))throw std::invalid_argument("Media track expired");}
    if(action==L"seek"&&!version)throw std::invalid_argument("Seek requires media track identity");
    bool accepted = false;
    ULONGLONG deadline = GetTickCount64() + 4000;
    if(action==L"seek"){
        auto value=args.TryLookup(L"positionMs");if(!value||value.ValueType()!=JsonValueType::Number)throw std::invalid_argument("Missing seek position");double ms=value.GetNumber();
        auto playback = session.GetPlaybackInfo();
        auto timeline = session.GetTimelineProperties();
        if (!playback || !timeline)
            throw std::invalid_argument("Seek unavailable or outside timeline");
        auto controls = playback.Controls();
        double low=double((timeline.MinSeekTime()-timeline.StartTime()).count())/10000.,high=double((timeline.MaxSeekTime()-timeline.StartTime()).count())/10000.;
        if(!controls||!controls.IsPlaybackPositionEnabled()||!std::isfinite(ms)||ms<std::max(0.,low)||ms>high||high<=low||ms>604800000.)throw std::invalid_argument("Seek unavailable or outside timeline");
        long double ticks=static_cast<long double>(timeline.StartTime().count())+ms*10000.L;if(ticks<0||ticks>INT64_MAX)throw std::invalid_argument("Seek timestamp exceeds bound");
        if(std::wstring(version.GetString())!=identity+L":"+std::to_wstring(offered->track->load()))throw std::invalid_argument("Media track changed during seek");
        accepted=Await(session.TryChangePlaybackPositionAsync(static_cast<int64_t>(ticks)),impl->state,deadline);
    }
    else if (action == L"play")
        accepted = Await(session.TryPlayAsync(), impl->state, deadline);
    else if (action == L"pause")
        accepted = Await(session.TryPauseAsync(), impl->state, deadline);
    else if (action == L"toggle")
        accepted = Await(session.TryTogglePlayPauseAsync(), impl->state, deadline);
    else if (action == L"next")
        accepted = Await(session.TrySkipNextAsync(), impl->state, deadline);
    else
        accepted = Await(session.TrySkipPreviousAsync(), impl->state, deadline);
    JsonObject result;
    Flag(result, L"accepted", accepted);
    return result;
}
JsonObject MediaProvider::Artwork(JsonObject const &args)
{
    auto identity = RequiredText(args, L"sessionId", 128);
    auto session = impl->Resolve(identity);
    auto offered = std::find_if(impl->sessions.begin(), impl->sessions.end(), [&](auto const &item) {
        return item.id == identity;
    });
    auto generation = offered->track;
    const auto track = generation->load();
    auto version = args.TryLookup(L"trackId");
    JsonObject result;
    Flag(result, L"available", false);
    if (version && (version.ValueType() != JsonValueType::String ||
                    std::wstring(version.GetString()) != identity + L":" + std::to_wstring(track)))
        return result;

    ULONGLONG deadline = GetTickCount64() + 4000;
    try
    {
        auto properties = Await(session.TryGetMediaPropertiesAsync(), impl->state, deadline);
        auto thumbnail = properties ? properties.Thumbnail() : nullptr;
        if (!thumbnail || generation->load() != track)
            return result;
        auto source = Await(thumbnail.OpenReadAsync(), impl->state, deadline);
        if (!source || generation->load() != track)
            return result;
        auto stream = ArtworkStream(source, impl->state, deadline);
        if (!stream || generation->load() != track)
            return result;

        auto size = uint32_t(stream.Size());
        DataReader reader{stream.GetInputStreamAt(0)};
        if (Await(reader.LoadAsync(size), impl->state, deadline) != size || generation->load() != track)
            return result;

        auto buffer = reader.ReadBuffer(size);
        Text(result, L"base64", winrt::Windows::Security::Cryptography::CryptographicBuffer::EncodeToBase64String(buffer));
        Text(result, L"contentType", stream == source.as<IRandomAccessStream>() ? std::wstring(source.ContentType()) : L"image/jpeg");
        Text(result, L"trackId", identity + L":" + std::to_wstring(track));
        Flag(result, L"available", true);
    }
    catch (winrt::hresult_error const &error)
    {
        if (error.code() == E_OUTOFMEMORY)
            throw;
        Text(result, L"reason", L"cover-stream-unavailable");
    }
    return result;
}
} // namespace magic::system
