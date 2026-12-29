using System.IO;
using System.Net;
using System.Net.Http;
using System.Text.Json;

namespace MagicCommunity;

// Public release metadata only: prefers Gitee Releases for mainland China speed,
// then falls back to the GitHub fork releases API.
internal sealed class GiteeCommunityUpdateSource : ICommunityUpdateSource
{
    internal const string GiteeRepository = "gnakm/honor-magic-visual-community";
    internal static readonly Uri ReleasesPage = new("https://gitee.com/" + GiteeRepository + "/releases");
    internal static readonly Uri GiteeApiUrl = new("https://gitee.com/api/v5/repos/" + GiteeRepository + "/releases?per_page=50&direction=desc");
    internal const string FallbackGitHubRepository = "genmwang3-sudo/honor-magic-visual-community";
    internal static readonly Uri FallbackGitHubReleasesPage = new("https://github.com/" + FallbackGitHubRepository + "/releases");
    private const int ResponseLimit = 2 * 1024 * 1024;

    private readonly HttpClient http;
    private readonly GitHubReleaseVersion current;

    internal GiteeCommunityUpdateSource(HttpClient? http = null, string? version = null)
    {
        this.http = http ?? GitHubCommunityUpdateSource.SharedClient;
        current = GitHubReleaseVersion.Parse(version ?? AppController.Version)
            ?? throw new InvalidDataException("当前版本号无效，无法比较更新。");
    }

    public async Task<CommunityUpdateResult> Check(CancellationToken cancellation)
    {
        using var total = CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        total.CancelAfter(TimeSpan.FromSeconds(16));

        Exception? giteeError = null;
        try
        {
            using var giteeTimeout = CancellationTokenSource.CreateLinkedTokenSource(total.Token);
            giteeTimeout.CancelAfter(TimeSpan.FromSeconds(8));
            var giteeResult = await CheckGiteeApi(giteeTimeout.Token).ConfigureAwait(false);
            if (giteeResult.State != CommunityUpdateState.NoRelease)
                return giteeResult;
        }
        catch (Exception error) when (GitHubCommunityUpdateSource.Retryable(error) && !cancellation.IsCancellationRequested)
        {
            giteeError = error;
        }

        cancellation.ThrowIfCancellationRequested();
        try
        {
            return await CheckGitHubForkApi(total.Token).ConfigureAwait(false);
        }
        catch (Exception fallbackError) when (GitHubCommunityUpdateSource.Retryable(fallbackError) && !cancellation.IsCancellationRequested)
        {
            if (giteeError is null)
                return new(CommunityUpdateState.NoRelease, Detail: "Gitee 与 GitHub 备用发布页暂无适用于当前通道的版本。");
            throw new HttpRequestException("暂时无法获取更新信息，请稍后重试或打开 Gitee 发布页。", new AggregateException(giteeError, fallbackError));
        }
    }

    internal async Task<CommunityUpdateResult> CheckGiteeApi(CancellationToken cancellation)
    {
        using var request = new HttpRequestMessage(HttpMethod.Get, GiteeApiUrl);
        request.Headers.UserAgent.ParseAdd("MagicCommunity/" + AppController.Version);
        request.Headers.Accept.ParseAdd("application/json");
        using var response = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, cancellation).ConfigureAwait(false);
        if (response.StatusCode is HttpStatusCode.Forbidden or HttpStatusCode.TooManyRequests)
            throw new HttpRequestException("Gitee 暂时限制了检查请求，请稍后重试。");
        response.EnsureSuccessStatusCode();
        await response.Content.LoadIntoBufferAsync(ResponseLimit, cancellation).ConfigureAwait(false);
        using var data = JsonDocument.Parse(await response.Content.ReadAsStreamAsync(cancellation).ConfigureAwait(false), new JsonDocumentOptions { MaxDepth = 24 });
        var releases = data.RootElement;
        if (releases.ValueKind != JsonValueKind.Array || releases.GetArrayLength() > 100)
            throw new InvalidDataException("Gitee 返回的发布列表无效。");

        var (best, bestVersion) = SelectBest(releases, ReleasesPage, "gitee.com");
        cancellation.ThrowIfCancellationRequested();
        return BuildResult(best, bestVersion, "Gitee Releases");
    }

    internal async Task<CommunityUpdateResult> CheckGitHubForkApi(CancellationToken cancellation)
    {
        CommunityRelease? best = null;
        GitHubReleaseVersion? bestVersion = null;
        await foreach (var releases in GitHubCommunityUpdateSource.ReadPublicReleasePages(FallbackGitHubRepository, http, cancellation).ConfigureAwait(false))
        {
            var (pageBest, pageVersion) = SelectBest(releases, FallbackGitHubReleasesPage, "github.com");
            if (pageVersion is not null && (bestVersion is null || pageVersion.CompareTo(bestVersion) > 0))
            {
                best = pageBest;
                bestVersion = pageVersion;
            }
        }
        cancellation.ThrowIfCancellationRequested();
        return BuildResult(best, bestVersion, "GitHub Releases（备用）");
    }

    private (CommunityRelease? Best, GitHubReleaseVersion? Version) SelectBest(
        JsonElement releases, Uri releasesPage, string expectedHost)
    {
        CommunityRelease? best = null;
        GitHubReleaseVersion? bestVersion = null;

        foreach (var item in releases.EnumerateArray())
        {
            if (item.ValueKind != JsonValueKind.Object) continue;
            if (GitHubCommunityUpdateSource.Flag(item, "draft")) continue;
            string tag = GitHubCommunityUpdateSource.Text(item, "tag_name");
            var candidate = GitHubReleaseVersion.Parse(tag);
            if (candidate is null) continue;
            if (!current.Prerelease && (candidate.Prerelease || GitHubCommunityUpdateSource.Flag(item, "prerelease"))) continue;
            if (bestVersion is not null && candidate.CompareTo(bestVersion) <= 0) continue;

            string notes = GitHubCommunityUpdateSource.Text(item, "body");
            if (notes.Length > 65536) notes = notes[..65536];
            var pageUri = new Uri(releasesPage.AbsoluteUri + "/tag/" + Uri.EscapeDataString(tag));
            Uri? downloadUri = ExtractInstallerDownload(item, expectedHost);

            var release = new CommunityRelease(tag, notes, pageUri, downloadUri);
            CommunityUpdateWindow.ValidateRelease(release);
            best = release;
            bestVersion = candidate;
        }
        return (best, bestVersion);
    }

    private static Uri? ExtractInstallerDownload(JsonElement releaseItem, string expectedHost)
    {
        if (!releaseItem.TryGetProperty("assets", out var assets) || assets.ValueKind != JsonValueKind.Array)
            return null;
        foreach (var asset in assets.EnumerateArray())
        {
            if (asset.ValueKind != JsonValueKind.Object) continue;
            string name = GitHubCommunityUpdateSource.Text(asset, "name");
            string rawUrl = GitHubCommunityUpdateSource.Text(asset, "browser_download_url");
            if (string.IsNullOrWhiteSpace(rawUrl)) continue;
            bool isExe = name.EndsWith(".exe", StringComparison.OrdinalIgnoreCase)
                || rawUrl.EndsWith(".exe", StringComparison.OrdinalIgnoreCase);
            if (!isExe) continue;
            if (Uri.TryCreate(rawUrl, UriKind.Absolute, out var uri)
                && uri.Scheme == Uri.UriSchemeHttps
                && uri.Host.Equals(expectedHost, StringComparison.OrdinalIgnoreCase)
                && string.IsNullOrEmpty(uri.UserInfo))
            {
                return uri;
            }
        }
        return null;
    }

    private CommunityUpdateResult BuildResult(CommunityRelease? best, GitHubReleaseVersion? bestVersion, string label)
    {
        if (best is null)
            return new(CommunityUpdateState.NoRelease, Detail: $"{label} 暂未发现适用于当前通道的已发布版本。");
        return bestVersion!.CompareTo(current) > 0
            ? new(CommunityUpdateState.Available, best, $"更新来源：{label}。点击下方按钮下载安装包或查看发布说明。")
            : new(CommunityUpdateState.Latest, Detail: $"当前版本不低于 {label} 已发布的最新适用版本。");
    }
}
