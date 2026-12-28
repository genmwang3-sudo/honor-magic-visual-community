using System.IO;
using System.Net.Http;
using System.Text.Json;
using System.Xml;
using System.Xml.Linq;

namespace MagicCommunity;

internal sealed record InterconnectRelease(string Version, Uri Page, bool Prerelease);

internal static class GitHubInterconnectUpdates
{
    internal const string Repository = "littletaro97-arch/magic-interconnect-android";
    private const string ReleaseRoot = "https://github.com/" + Repository + "/releases";
    private const string TagPrefix = ReleaseRoot + "/tag/";
    private const int FeedLimit = 512 * 1024;
    internal static readonly Uri ReleasesPage = new(ReleaseRoot);
    internal static readonly Uri FeedUrl = new(ReleaseRoot + ".atom");
    private static readonly XNamespace Atom = "http://www.w3.org/2005/Atom";

    internal static async Task<InterconnectRelease?> Check(CancellationToken cancellation, HttpClient? http = null)
    {
        http ??= GitHubCommunityUpdateSource.SharedClient;
        using var total = CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        total.CancelAfter(TimeSpan.FromSeconds(12));
        using var api = CancellationTokenSource.CreateLinkedTokenSource(total.Token);
        api.CancelAfter(TimeSpan.FromSeconds(7));
        try { return await CheckApi(http, api.Token).ConfigureAwait(false); }
        catch (Exception error) when (GitHubCommunityUpdateSource.Retryable(error) && !cancellation.IsCancellationRequested)
        {
            try { return await CheckFeed(http, total.Token).ConfigureAwait(false); }
            catch (Exception fallback) when (!cancellation.IsCancellationRequested &&
                (GitHubCommunityUpdateSource.Retryable(fallback) || fallback is XmlException))
            {
                throw new HttpRequestException("暂时无法检查，请稍后重试。", new AggregateException(error, fallback));
            }
        }
    }

    private static async Task<InterconnectRelease?> CheckApi(HttpClient http, CancellationToken cancellation)
    {
        InterconnectRelease? latest = null;
        GitHubReleaseVersion? highest = null;
        await foreach (var page in GitHubCommunityUpdateSource.ReadPublicReleasePages(Repository, http, cancellation).ConfigureAwait(false))
        {
            foreach (var release in page.EnumerateArray())
            {
                if (release.ValueKind != JsonValueKind.Object) throw new InvalidDataException("GitHub 发布信息无效。");
                if (GitHubCommunityUpdateSource.Flag(release, "draft")) continue;
                Select(GitHubCommunityUpdateSource.Text(release, "tag_name"),
                    GitHubCommunityUpdateSource.Flag(release, "prerelease"), ref latest, ref highest);
            }
        }
        cancellation.ThrowIfCancellationRequested();
        return latest;
    }

    private static async Task<InterconnectRelease?> CheckFeed(HttpClient http, CancellationToken cancellation)
    {
        using var request = new HttpRequestMessage(HttpMethod.Get, FeedUrl);
        request.Headers.UserAgent.ParseAdd("MagicCommunity/" + AppController.Version);
        request.Headers.Accept.ParseAdd("application/atom+xml");
        request.Headers.CacheControl = new() { NoCache = true };
        using var response = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, cancellation).ConfigureAwait(false);
        response.EnsureSuccessStatusCode();
        await response.Content.LoadIntoBufferAsync(FeedLimit, cancellation).ConfigureAwait(false);
        using var stream = await response.Content.ReadAsStreamAsync(cancellation).ConfigureAwait(false);
        using var reader = XmlReader.Create(stream, new XmlReaderSettings
        {
            Async = true, DtdProcessing = DtdProcessing.Prohibit, XmlResolver = null, MaxCharactersInDocument = FeedLimit
        });
        var feed = (await XDocument.LoadAsync(reader, LoadOptions.None, cancellation).ConfigureAwait(false)).Root;
        if (feed?.Name != Atom + "feed") throw new InvalidDataException("GitHub 发布订阅格式无效。");

        InterconnectRelease? latest = null;
        GitHubReleaseVersion? highest = null;
        foreach (var entry in feed.Elements(Atom + "entry"))
        {
            foreach (var link in entry.Elements(Atom + "link"))
            {
                string href = (string?)link.Attribute("href") ?? "";
                if (href.StartsWith(TagPrefix, StringComparison.Ordinal))
                    Select(Uri.UnescapeDataString(href[TagPrefix.Length..]), false, ref latest, ref highest);
            }
        }
        cancellation.ThrowIfCancellationRequested();
        return latest;
    }

    private static void Select(string tag, bool prerelease, ref InterconnectRelease? latest, ref GitHubReleaseVersion? highest)
    {
        var version = GitHubReleaseVersion.Parse(tag);
        if (version is null || version.CompareTo(highest) <= 0) return;
        highest = version;
        latest = new(tag, new(TagPrefix + Uri.EscapeDataString(tag)), prerelease || version.Prerelease);
    }
}
