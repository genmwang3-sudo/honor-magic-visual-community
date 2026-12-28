using System.Runtime.InteropServices;
using System.Net.Http.Headers;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Threading.Channels;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

internal static class Program
{
    [STAThread]
    private static int Main(string[] args)
    {
        if (args.Length is < 2 or > 3 ||
            !Uri.TryCreate(args[0], UriKind.Absolute, out var page) ||
            page.Scheme != Uri.UriSchemeHttp || page.Host != "127.0.0.1" ||
            page.AbsolutePath != "/cast-window" || page.Query.Length != 0 ||
            page.Fragment.Length != 0 || page.UserInfo.Length != 0 ||
            !Path.IsPathFullyQualified(args[1]) ||
            (args.Length == 3 && args[2] != "--verify"))
            return 2;

        var verify = args.Length == 3;
        var inputKey = verify ? null : Console.ReadLine();
        if (!verify && (inputKey is null || !Regex.IsMatch(inputKey, "\\A[a-f0-9]{64}\\z"))) return 2;
        ApplicationConfiguration.Initialize();
        using var form = new CastWindow(page, args[1], inputKey, verify);
        Application.Run(form);
        return form.Result;
    }
}

internal sealed class CastWindow : Form
{
    private const int WmNcCalcSize = 0x0083, WmNcHitTest = 0x0084;
    private const int WmEnterSizeMove = 0x0231, WmExitSizeMove = 0x0232;
    private static readonly Color Canvas = Color.FromArgb(23, 27, 35);
    private static readonly Color Toolbar = Color.FromArgb(36, 42, 53);
    private readonly Uri page;
    private readonly string profile;
    private readonly Label title = new() { Dock = DockStyle.Fill, Text = "投屏", TextAlign = ContentAlignment.MiddleLeft, Padding = new Padding(12, 0, 0, 0) };
    private readonly WebView2 browser = new() { Dock = DockStyle.Fill, DefaultBackgroundColor = Canvas };
    private readonly Button pin = MakeButton("置顶");
    private readonly Button close = MakeButton("关闭");
    private readonly Panel header = new() { Dock = DockStyle.Top, BackColor = Toolbar };
    private readonly Label controlsStatus = new() { Dock = DockStyle.Bottom, Text = "键鼠共享 · 未开启",
        TextAlign = ContentAlignment.MiddleLeft, Padding = new Padding(12, 0, 0, 0), BackColor = Toolbar, ForeColor = Color.Gainsboro };
    private Size frame = new(360, 640);
    private readonly CancellationTokenSource lifetime = new();
    private readonly Channel<(string Json, long At)> inputs = Channel.CreateBounded<(string, long)>(24);
    private readonly HttpClient? inputClient;
    private bool control, resourcesDisposed, verifying, userSized, measuredFrame;
    private Size? sizeAtDragStart;
    private System.Windows.Forms.Timer? verificationTimer;

    public int Result { get; private set; }

    public CastWindow(Uri page, string profile, string? inputKey, bool verify)
    {
        this.page = page;
        this.profile = profile;
        Text = "互联 · 投屏";
        FormBorderStyle = FormBorderStyle.None;
        StartPosition = FormStartPosition.Manual;
        BackColor = Canvas;
        ForeColor = Color.White;
        Font = new Font("Microsoft YaHei UI", 9F);
        KeyPreview = true;
        AccessibleName = Text;

        close.Click += (_, _) => Close();
        pin.Click += (_, _) => TogglePin();
        title.MouseDown += DragWindow;
        header.Controls.Add(title);
        header.Controls.Add(pin);
        header.Controls.Add(close);
        Controls.Add(browser);
        Controls.Add(header);
        Controls.Add(controlsStatus);
        SetWindowSize(center: true);
        DpiChanged += (_, _) => BeginInvoke(() => SetWindowSize());
        KeyDown += (_, eventArgs) => { if (eventArgs.KeyCode == Keys.Escape) Close(); };
        Shown += async (_, _) => await InitializeBrowser();

        if (inputKey is not null)
        {
            inputClient = new HttpClient(new HttpClientHandler { AllowAutoRedirect = false, UseCookies = false, UseProxy = false })
                { BaseAddress = page, Timeout = TimeSpan.FromSeconds(2) };
            inputClient.DefaultRequestHeaders.Add("X-Interconnect-Cast-Control", inputKey);
            _ = ForwardInput(lifetime.Token);
        }
        if (verify)
        {
            ShowInTaskbar = false;
            Opacity = 0;
            Result = 4;
            verificationTimer = new System.Windows.Forms.Timer { Interval = 10000 };
            verificationTimer.Tick += (_, _) => Close();
            verificationTimer.Start();
        }
    }

    private static Button MakeButton(string label)
    {
        var button = new Button { Dock = DockStyle.Right, FlatStyle = FlatStyle.Flat, Text = label, TabStop = true, ForeColor = Color.White, BackColor = Toolbar };
        button.FlatAppearance.BorderSize = 0;
        button.FlatAppearance.MouseOverBackColor = Color.FromArgb(56, 64, 81);
        return button;
    }

    private void TogglePin()
    {
        TopMost = !TopMost;
        pin.Text = TopMost ? "取消置顶" : "置顶";
    }

    private void SetWindowSize(bool center = false)
    {
        header.Height = ScalePixels(36);
        controlsStatus.Height = ScalePixels(25);
        pin.Width = ScalePixels(78);
        close.Width = ScalePixels(57);
        Padding = new Padding(ScalePixels(5));
        MinimumSize = new Size(ScalePixels(220), ScalePixels(170));
        if (userSized || sizeAtDragStart.HasValue) return;
        var workArea = (center ? Screen.FromPoint(Cursor.Position) : Screen.FromControl(this)).WorkingArea;
        var padding = ScalePixels(12);
        var chrome = new Size(Padding.Horizontal, Padding.Vertical + header.Height + controlsStatus.Height);
        var fittingScale = Math.Min(
            (workArea.Width - 2d * padding - chrome.Width) / frame.Width,
            (workArea.Height - 2d * padding - chrome.Height) / frame.Height);
        var minimumScale = Math.Max(
            (MinimumSize.Width - chrome.Width) / (double)frame.Width,
            (MinimumSize.Height - chrome.Height) / (double)frame.Height);
        var scale = Math.Min(fittingScale, Math.Max(1d, minimumScale));
        var targetSize = new Size(Math.Max(MinimumSize.Width, (int)Math.Round(frame.Width * scale) + chrome.Width),
            Math.Max(MinimumSize.Height, (int)Math.Round(frame.Height * scale) + chrome.Height));
        var anchor = center ? new Point(workArea.Left + workArea.Width / 2, workArea.Top + workArea.Height / 2)
            : new Point(Left + Width / 2, Top + Height / 2);
        var x = Math.Clamp(anchor.X - targetSize.Width / 2, workArea.Left, Math.Max(workArea.Left, workArea.Right - targetSize.Width));
        var y = Math.Clamp(anchor.Y - targetSize.Height / 2, workArea.Top, Math.Max(workArea.Top, workArea.Bottom - targetSize.Height));
        SetBounds(x, y, targetSize.Width, targetSize.Height);
    }

    private int ScalePixels(int value) => (int)Math.Round(value * DeviceDpi / 96d);

    protected override CreateParams CreateParams
    {
        get
        {
            var parameters = base.CreateParams;
            parameters.Style |= 0x00040000; // WS_THICKFRAME enables the native sizing loop.
            return parameters;
        }
    }

    protected override void WndProc(ref Message message)
    {
        switch (message.Msg)
        {
            case WmNcCalcSize:
                message.Result = 0;
                return;
            case WmNcHitTest when WindowState == FormWindowState.Normal:
                var coordinates = message.LParam.ToInt64();
                var point = PointToClient(new Point((short)coordinates, (short)(coordinates >> 16)));
                var hit = ResizeHit(point);
                if (hit != 0)
                {
                    message.Result = hit;
                    return;
                }
                break;
            case WmEnterSizeMove:
                sizeAtDragStart = Size;
                break;
            case WmExitSizeMove:
                userSized |= sizeAtDragStart.HasValue && sizeAtDragStart.Value != Size;
                sizeAtDragStart = null;
                break;
        }
        base.WndProc(ref message);
    }

    private int ResizeHit(Point point)
    {
        if (!ClientRectangle.Contains(point)) return 0;
        var horizontal = point.X < Padding.Left ? -1 : point.X >= ClientSize.Width - Padding.Right ? 1 : 0;
        var vertical = point.Y < Padding.Top ? -1 : point.Y >= ClientSize.Height - Padding.Bottom ? 1 : 0;
        return (horizontal, vertical) switch
        {
            (-1, -1) => 13, (1, -1) => 14, (-1, 1) => 16, (1, 1) => 17,
            (-1, 0) => 10, (1, 0) => 11, (0, -1) => 12, (0, 1) => 15,
            _ => 0
        };
    }

    private async Task InitializeBrowser()
    {
        try
        {
            var environment = await CoreWebView2Environment.CreateAsync(userDataFolder: profile);
            if (IsDisposed) return;
            await browser.EnsureCoreWebView2Async(environment);
            if (IsDisposed) return;
            var core = browser.CoreWebView2;
            core.Settings.AreDefaultContextMenusEnabled = false;
            core.Settings.AreDevToolsEnabled = false;
            core.Settings.AreBrowserAcceleratorKeysEnabled = false;
            core.NavigationStarting += (_, e) => e.Cancel = !String.Equals(e.Uri, page.AbsoluteUri, StringComparison.Ordinal);
            core.NewWindowRequested += (_, e) => e.Handled = true;
            core.PermissionRequested += (_, e) => e.State = CoreWebView2PermissionState.Deny;
            core.DownloadStarting += (_, e) => e.Cancel = true;
            core.WebMessageReceived += OnWebMessage;
            core.Navigate(page.AbsoluteUri);
        }
        catch (Exception)
        {
            if (IsDisposed) return;
            Result = 3;
            if (verificationTimer is not null) { Close(); return; }
            browser.Visible = false;
            var unavailable = new Label { Dock = DockStyle.Fill, TextAlign = ContentAlignment.MiddleCenter,
                Text = "投屏窗口无法启动\n请检查 Microsoft Edge WebView2 运行时", ForeColor = Color.White };
            Controls.Add(unavailable);
            unavailable.BringToFront();
            header.BringToFront();
        }
    }

    private void OnWebMessage(object? sender, CoreWebView2WebMessageReceivedEventArgs e)
    {
        if (!String.Equals(e.Source, page.AbsoluteUri, StringComparison.Ordinal)) return;
        try
        {
            var json = e.WebMessageAsJson;
            if (json.Length > 4096) return;
            using var message = JsonDocument.Parse(json);
            var root = message.RootElement;
            if (root.ValueKind != JsonValueKind.Object) return;
            if (root.TryGetProperty("kind", out var kind) && kind.ValueKind == JsonValueKind.String && kind.GetString() == "input")
            {
                if (inputClient is not null && control && GetAncestor(GetForegroundWindow(), 2) == Handle &&
                    root.TryGetProperty("command", out var command) && command.ValueKind == JsonValueKind.Object)
                    inputs.Writer.TryWrite((command.GetRawText(), Environment.TickCount64));
                return;
            }
            control = root.TryGetProperty("control", out var enabled) && enabled.ValueKind == JsonValueKind.True;
            controlsStatus.Text = control ? "键鼠共享 · 可控制" : "键鼠共享 · 未开启";
            if (!root.TryGetProperty("width", out var w) || w.ValueKind != JsonValueKind.Number || !w.TryGetInt32(out var width) ||
                !root.TryGetProperty("height", out var h) || h.ValueKind != JsonValueKind.Number || !h.TryGetInt32(out var height) ||
                width is < 16 or > 1280 || height is < 16 or > 1280) return;

            if (!measuredFrame)
            {
                frame = new Size(width, height);
                measuredFrame = true;
                SetWindowSize();
            }
            if (verificationTimer is not null && !verifying) BeginInvoke(VerifyWindow);
        }
        catch (JsonException) { }
    }

    private async Task ForwardInput(CancellationToken token)
    {
        try
        {
            await foreach (var item in inputs.Reader.ReadAllAsync(token).ConfigureAwait(false))
            {
                if (Environment.TickCount64 - item.At > 800) continue;
                try
                {
                    using var body = new ByteArrayContent(Encoding.UTF8.GetBytes(item.Json));
                    body.Headers.ContentType = new MediaTypeHeaderValue("application/json");
                    using var response = await inputClient!.PostAsync("/api/cast/control", body, token).ConfigureAwait(false);
                }
                catch (HttpRequestException) { }
                catch (OperationCanceledException) when (!token.IsCancellationRequested) { }
            }
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (ObjectDisposedException) when (token.IsCancellationRequested) { }
    }

    private async void VerifyWindow()
    {
        if (verifying) return;
        verifying = true;
        TogglePin();
        var pinned = TopMost && (GetWindowLong(Handle, -20) & 8) != 0;
        TogglePin();
        var unpinned = !TopMost && (GetWindowLong(Handle, -20) & 8) == 0;
        var initialLayout = $"frame={frame}, form={Size}, client={ClientSize}, view={browser.ClientSize}, dpi={DeviceDpi}, work={Screen.FromControl(this).WorkingArea}";
        var aspectDifference = Math.Abs(browser.ClientSize.Height - (double)browser.ClientSize.Width * frame.Height / frame.Width);
        Result = 5;
        var resized = VerifyResize();
        if (pinned && unpinned && aspectDifference <= 2 && resized)
        {
            const string ready = """
                (() => {
                  const image = document.querySelector('#frame');
                  const video = document.querySelector('.cast-surface');
                  return Boolean(image && !image.hidden && image.naturalWidth > 0 || video && !video.hidden);
                })()
                """;
            try
            {
                for (int attempt = 0; attempt < 50 && !IsDisposed; attempt++)
                {
                    if (await browser.CoreWebView2.ExecuteScriptAsync(ready) == "true")
                    {
                        Result = 0;
                        break;
                    }
                    await Task.Delay(100);
                }
            }
            catch (InvalidOperationException) { }
        }
        if (IsDisposed) return;
        if (Result != 0) Console.Error.WriteLine($"Verify failed: pinned={pinned}, unpinned={unpinned}, aspectDifference={aspectDifference:F2}, resized={resized}, {initialLayout}");
        Close();
    }

    private bool VerifyResize()
    {
        nint HitTest(Point point)
        {
            var screenPoint = PointToScreen(point);
            var coordinates = (ushort)screenPoint.X | (screenPoint.Y << 16);
            return SendMessage(Handle, WmNcHitTest, 0, coordinates);
        }
        if ((GetWindowLong(Handle, -16) & 0x00040000) == 0 || HitTest(Point.Empty) != 13
            || HitTest(new Point(ClientSize.Width - 1, ClientSize.Height - 1)) != 17)
            return false;

        var resized = new Size(Width + 24, Height - 32);
        SendMessage(Handle, WmEnterSizeMove, 0, 0);
        Size = resized;
        SendMessage(Handle, WmExitSizeMove, 0, 0);
        var original = frame;
        frame = new Size(original.Height, original.Width);
        SetWindowSize();
        frame = original;
        return Size == resized && userSized && browser.ClientSize.Width == ClientSize.Width - Padding.Horizontal;
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing && !resourcesDisposed)
        {
            resourcesDisposed = true;
            verificationTimer?.Dispose();
            inputs.Writer.TryComplete();
            lifetime.Cancel();
            inputClient?.Dispose();
            lifetime.Dispose();
        }
        base.Dispose(disposing);
    }

    private void DragWindow(object? sender, MouseEventArgs e)
    {
        if (e.Button != MouseButtons.Left) return;
        ReleaseCapture();
        SendMessage(Handle, 0x00A1, (nint)2, 0);
    }

    [DllImport("user32.dll")] private static extern bool ReleaseCapture();
    [DllImport("user32.dll")] private static extern nint GetForegroundWindow();
    [DllImport("user32.dll")] private static extern nint GetAncestor(nint handle, uint flags);
    [DllImport("user32.dll")] private static extern nint SendMessage(nint handle, uint message, nint wParam, nint lParam);
    [DllImport("user32.dll", EntryPoint = "GetWindowLongW")] private static extern int GetWindowLong(nint handle, int index);
}
