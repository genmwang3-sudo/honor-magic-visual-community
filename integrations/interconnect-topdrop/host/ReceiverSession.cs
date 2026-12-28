using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using MagicCommunity;

namespace Magic.Interconnect.Host;

internal sealed record LaunchSettings(string Directory, string Host, string NicId, string? ExpectedPeer,
    int? Port, int? DownloadPort, int? PanelPort, int? NativePort, bool UsbOnly=false);

internal static class ReceiverSession
{
    internal static readonly int[] PhonePorts = [18443, 18444, 18445, 18449, 18451, 18453];

    internal static int SelectPort(IPAddress address, int preferred, int? previous, int? fixedPort,
        HashSet<int> reserved, int[]? allowed = null)
    {
        IEnumerable<int> candidates = fixedPort is int exact ? [exact] :
            new[] {previous ?? -1, preferred}.Concat(allowed ?? [0]).Distinct();
        foreach (int port in candidates)
        {
            if (port == 0 ? fixedPort.HasValue || allowed != null : port is < 1024 or > 65535 || reserved.Contains(port)) continue;
            if (allowed != null && !allowed.Contains(port)) continue;
            for (int attempt = 0; attempt < (port == 0 ? 8 : 1); attempt++)
            {
                using var socket = new TcpListener(address, port) {ExclusiveAddressUse = true};
                try
                {
                    socket.Start();
                    int bound = ((IPEndPoint)socket.LocalEndpoint).Port;
                    if (reserved.Add(bound)) return bound;
                }
                catch (SocketException ex) when (ex.SocketErrorCode is SocketError.AddressAlreadyInUse or SocketError.AccessDenied) { break; }
            }
        }
        throw new IOException("INTERCONNECT_PORT_BUSY");
    }

    internal static InterconnectLanMonitor.Selection Validate(LaunchSettings options, InterconnectLanMonitor.Adapter[] adapters, JsonObject old)
    {
        var selected = InterconnectLanMonitor.SelectLegacy(adapters, options.Host, options.NicId);
        if (options.UsbOnly && (options.ExpectedPeer != null ||
            selected != InterconnectLanMonitor.Select(adapters, options.NicId, usbOnly:true)))
            throw new IOException("usb_network_changed");
        string data = Path.GetDirectoryName(Path.GetDirectoryName(options.Directory))!;
        var prior = InterconnectLanMonitor.ReadRemembered(data);
        if (options.ExpectedPeer == null)
        {
            if (prior?.Id != selected.Id || prior.Host != selected.Host) throw new IOException("network_lease_changed");
        }
        else if (old["host"]?.GetValue<string>() != options.Host ||
                 old["interfaceId"]?.GetValue<string>() is {Length: >0} id && id != selected.Id ||
                 File.Exists(Path.Combine(data, "interconnect-interface.json")) && prior?.Id != selected.Id)
            throw new IOException("legacy_network_changed");
        return selected;
    }

    internal static JsonObject Config(LaunchSettings options, InterconnectLanMonitor.Selection selected, JsonObject old)
    {
        var config = (JsonObject)old.DeepClone();
        var used = new HashSet<int>();
        var address = IPAddress.Parse(selected.Host);
        config["host"] = selected.Host;
        if (options.ExpectedPeer == null)
        {
            config["interfaceId"] = selected.Id;
            config["interfaceName"] = selected.Name;
        }
        config["port"] = SelectPort(address, 18451, (int?)old["port"], options.Port, used, PhonePorts);
        config["downloadPort"] = SelectPort(address, 18088, (int?)old["downloadPort"], options.DownloadPort, used);
        config["panelPort"] = SelectPort(IPAddress.Loopback, 18455, (int?)old["panelPort"], options.PanelPort, used);
        config["nativePort"] = SelectPort(IPAddress.Loopback, 18456, (int?)old["nativePort"], options.NativePort, used);
        config["downloadTarget"] = "downloads";
        config["deviceName"] ??= Environment.MachineName;
        config["filesV1Only"] ??= false;
        config.Remove("pwshPath");
        return config;
    }

    private static void CheckPrevious(string directory, string node)
    {
        var record = Platform.Previous(Path.Combine(directory, "receiver.pid"), 64);
        if (record == null) return;
        if (!int.TryParse(Encoding.UTF8.GetString(record).Trim(), out int pid) || pid <= 0) throw new IOException("invalid_receiver_pid");
        try
        {
            using var previous = Process.GetProcessById(pid);
            if (!previous.HasExited && string.Equals(previous.MainModule?.FileName, node, StringComparison.OrdinalIgnoreCase))
                throw new IOException("receiver_already_running");
        }
        catch (ArgumentException) { } // PID no longer exists. Never terminate a looked-up process.
        catch (InvalidOperationException) { } // Already exited.
    }

    internal static Task Start(LaunchSettings options, string component, TextReader owner, TextWriter reply) =>
        Start(options, component, owner, reply, () => new InterconnectLanMonitor.WindowsAdapters().Read(options.UsbOnly), Config);

    internal static async Task Start(LaunchSettings options, string component, TextReader owner, TextWriter reply,
        Func<InterconnectLanMonitor.Adapter[]> adapters,
        Func<LaunchSettings, InterconnectLanMonitor.Selection, JsonObject, JsonObject> configure)
    {
        string directory = options.Directory;
        string node = Path.GetFullPath(Path.Combine(component, "runtime", "node.exe"));
        if (!File.Exists(node) || !File.Exists(Path.Combine(component, "receiver", "dist", "hulian.apk")))
            throw new IOException("receiver_payload_missing");
        bool created = !Directory.Exists(directory);
        Platform.SecureDirectory(directory);
        try
        {
            using var lease = new FileStream(Path.Combine(directory, "startup-managed.lock"), FileMode.OpenOrCreate,
                FileAccess.ReadWrite, FileShare.None, 1, FileOptions.DeleteOnClose);
            CheckPrevious(directory, node);
            string conf = Path.Combine(directory, "config.json"), key = Path.Combine(directory, "server-key.dpapi"),
                cert = Path.Combine(directory, "server-cert.pem"), pairing = Path.Combine(directory, "pairing-state-v2.json");
            var before = Platform.Previous(conf);
            var old = before == null ? new JsonObject() : JsonNode.Parse(before)!.AsObject();
            var selected = Validate(options, adapters(), old);
            var next = JsonSerializer.SerializeToUtf8Bytes(configure(options, selected, old));
            var oldKey = Platform.Previous(key); var oldCert = Platform.Previous(cert);
            var oldPairing = Platform.Previous(pairing);
            Platform.Identity(directory, selected.Host, options.ExpectedPeer, DateTimeOffset.UtcNow);
            var newKey = Platform.Previous(key); var newCert = Platform.Previous(cert);
            try
            {
                // Node journals its own configuration and endpoint files while provisional.
                // The private pipe also lets it roll them back if this launcher dies.
                await RunChild(component, directory, next, owner, reply);
            }
            catch
            {
                // Never orphan a phone that paired during provisional startup.
                if ((Platform.Previous(pairing) ?? []).AsSpan().SequenceEqual(oldPairing ?? []))
                {
                    Platform.Restore(conf, before, next);
                    Platform.Restore(cert, oldCert, newCert);
                    Platform.Restore(key, oldKey, newKey);
                }
                throw;
            }
        }
        finally
        {
            if (created) try { Directory.Delete(directory, false); } catch (IOException) { }
        }
    }

    // Both control pipes belong to processes we created. A PID or editable JSON
    // never grants adoption or termination rights. No supervisor is resident after adoption.
    private static async Task RunChild(string component, string directory, byte[] configuration, TextReader owner, TextWriter reply)
    {
        string receiver = Path.GetFullPath(Path.Combine(component, "receiver"));
        var info = new ProcessStartInfo(Path.GetFullPath(Path.Combine(component, "runtime", "node.exe")))
        {
            WorkingDirectory = receiver, UseShellExecute = false, CreateNoWindow = true,
            RedirectStandardInput = true, RedirectStandardOutput = true, RedirectStandardError = true,
            StandardInputEncoding = new UTF8Encoding(false), StandardOutputEncoding = Encoding.UTF8
        };
        info.Environment.Remove("NODE_OPTIONS"); info.Environment.Remove("NODE_PATH");
        info.ArgumentList.Add(Path.Combine(receiver, "receiver-cli.mjs"));
        info.ArgumentList.Add(directory); info.ArgumentList.Add("--managed");
        using var child = Process.Start(info) ?? throw new IOException("receiver_start_failed");
        using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(30));
        var ct = deadline.Token;
        // Console.In can be synchronous even for ReadLineAsync on Windows. Only a
        // pending start has a reader. EOF is also how a dead desktop cancels a launch.
        var decision = Task.Run(() => owner.ReadLine());
        var exit = child.WaitForExitAsync(ct);
        // Drain diagnostic output without retaining credentials or waiting for an adopted process to exit.
        var stderr = child.StandardError.BaseStream.CopyToAsync(Stream.Null);
        _ = stderr.ContinueWith(task => { _ = task.Exception; }, TaskContinuationOptions.OnlyOnFaulted);
        bool adopted = false;
        try
        {
            child.StandardInput.NewLine = "\n";
            await child.StandardInput.WriteLineAsync(Convert.ToBase64String(configuration).AsMemory(), ct);
            await child.StandardInput.FlushAsync(ct);
            var ready = child.StandardOutput.ReadLineAsync(ct).AsTask();
            await Task.WhenAny(ready, decision, exit).WaitAsync(ct);
            if (decision.IsCompleted || await ready.WaitAsync(ct) != "ready") throw new IOException("receiver_start_interrupted");
            string pid = Path.Combine(directory, "receiver.pid");
            if (Encoding.UTF8.GetString(Platform.Previous(pid, 64) ?? []).Trim() != child.Id.ToString())
                throw new IOException("receiver_pid_mismatch");
            await reply.WriteLineAsync("ready"); await reply.FlushAsync();
            await Task.WhenAny(decision, exit).WaitAsync(ct);
            if (child.HasExited || await decision.WaitAsync(ct) != "adopt") throw new IOException("startup_not_adopted");
            await child.StandardInput.WriteLineAsync("adopt"); await child.StandardInput.FlushAsync();
            if (await child.StandardOutput.ReadLineAsync(ct).AsTask().WaitAsync(ct) != "adopted") throw new IOException("child_not_adopted");
            await reply.WriteLineAsync("adopted"); await reply.FlushAsync();
            adopted = true;
        }
        finally
        {
            if (!adopted && !child.HasExited)
            {
                child.StandardInput.Close();
                try { await child.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(1)); }
                catch (TimeoutException) { if (!child.HasExited) child.Kill(entireProcessTree: true); await child.WaitForExitAsync(); }
            }
            deadline.Cancel();
        }
    }
}
