using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;

namespace MagicCommunity;

// One worker per explicit recording. The caller verifies the active card and
// user consent before Toggle. No endpoint or folder lookup on passive reads.
internal sealed class CardRecorder : IDisposable
{
    const int Rate = 48000;
    internal const long MaxFrames = 6L * 3600 * Rate;
    readonly object gate = new();
    readonly Func<ISource> factory;
    readonly Func<string> folder;
    readonly Func<DateTime> clock;
    CancellationTokenSource? stop;
    Thread? worker;
    AutoResetEvent? change;
    long version, startVersion;
    volatile bool transition;
    bool disposed;
    volatile bool visible;
    string state = "idle";
    string? saved, error;
    long frames;
    double level;
    long at = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
    internal event Action? Changed;

    internal CardRecorder() : this(() => new Microphone(), RecordingsFolder, () => DateTime.Now) { }
    internal CardRecorder(Func<ISource> factory, Func<string> folder, Func<DateTime> clock)
        => (this.factory, this.folder, this.clock) = (factory, folder, clock);

    internal object Projection
    {
        get
        {
            lock (gate) return new { available = state != "error", state, version, elapsedMs = frames * 1000 / Rate,
                level = visible ? level : 0, savedFile = saved, error, at };
        }
    }
    internal bool Recording { get { lock (gate) return worker != null; } }
    internal string? SavedFile { get { lock (gate) return saved; } }
    internal void Demand(bool visible) => this.visible = visible;

    static string RecordingsFolder()
    {
        string docs = Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments, Environment.SpecialFolderOption.DoNotVerify);
        return ResolveDirectory(docs, CultureInfo.CurrentUICulture);
    }

    internal static string ResolveDirectory(string docs, CultureInfo culture)
    {
        if (!Path.IsPathFullyQualified(docs)) throw new DirectoryNotFoundException();
        // Keep redirected Documents. Windows may have created the localized and
        // English folders side by side. Never move existing user recordings.
        string english = Path.Combine(docs, "Sound Recordings");
        bool traditional = culture.Parent.Name == "zh-Hant" || culture.Name == "zh-Hant";
        string localized = Path.Combine(docs, traditional ? "錄音" : "录音");
        if (culture.TwoLetterISOLanguageName == "zh") return localized;
        if (!Directory.Exists(english) && Directory.Exists(localized)) return localized;
        return english;
    }

    internal void OpenFolder()
    {
        var directory = Directory.CreateDirectory(folder());
        Process.Start(new ProcessStartInfo(directory.FullName) { UseShellExecute = true })?.Dispose();
    }

    // A command is valid only for the control state actually displayed.
    // Meter publications do not invalidate clicks; transitions do.
    internal bool CanStart(long expected)
    {
        lock (gate) return !disposed && worker == null && version == expected;
    }

    internal bool Control(string kind, long expected)
    {
        lock (gate)
        {
            if (disposed || worker == null || stop!.IsCancellationRequested) return false;
            // Stop remains meaningful across pause/resume on this same take.
            if (kind == "recorder-stop" && expected > startVersion && expected <= version && state is "recording" or "paused")
            {
                stop.Cancel();
                return true;
            }
            if (version != expected) return false;
            if (!(kind == "recorder-pause" && state == "recording" ||
                  kind == "recorder-resume" && state == "paused")) return false;
            // Auto-reset coalesces duplicate requests until the worker
            // acknowledges the transition. No COM calls on the UI thread.
            if (transition) return false;
            transition = true;
            change!.Set();
            return true;
        }
    }

    internal void Toggle(bool allowStart)
    {
        lock (gate)
        {
            if (disposed) return;
            if (worker != null) { stop!.Cancel(); return; }
            if (!allowStart) return; // The previous recording may have completed since the click.
            state = "starting";
            startVersion = ++version;
            transition = false;
            change = new(false);
            saved = error = null;
            frames = 0;
            level = 0;
            stop = new();
            worker = new Thread(Run) { IsBackground = true, Name = "Magic card audio" };
            worker.SetApartmentState(ApartmentState.MTA);
            try { worker.Start(); }
            catch
            {
                Publish("error", 0, 0, failure: "no-device");
                throw;
            }
        }
    }

    internal void Stop()
    {
        Thread? active;
        lock (gate) { active = worker; stop?.Cancel(); }
        if (active != null && active != Thread.CurrentThread) active.Join(2000);
    }
    public void Dispose()
    {
        lock (gate) disposed = true;
        Stop();
    }

    void Publish(string next, long samples, double peak, string? name = null, string? failure = null)
    {
        lock (gate)
        {
            if (next != state) { version++; transition = false; }
            state = next;
            frames = samples;
            level = peak;
            saved = name;
            error = failure;
            at = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
            if (next is not ("recording" or "paused" or "saving"))
            {
                worker = null;
                change!.Dispose();
                change = null;
                stop!.Dispose();
                stop = null;
            }
        }
        try { Changed?.Invoke(); } catch { /* UI teardown must not interrupt encoding. */ }
    }

    // For device invalidation finish whatever has already been encoded.
    // Disk and encoder errors must never appear as a successful recording.
    [DllImport("ole32.dll")] static extern int CoInitializeEx(nint reserved, int flags);
    [DllImport("ole32.dll")] static extern void CoUninitialize();

    void Run()
    {
        int hr = CoInitializeEx(0, 0); // COINIT_MULTITHREADED
        if (hr < 0) { Publish("error", 0, 0, failure: "no-device"); return; }
        try { Capture(); }
        finally { CoUninitialize(); }
    }

    void Capture()
    {
        var token = stop!.Token;
        var control = change!;
        string? failure = null, name = null;
        long count = 0;
        bool input = true;
        try
        {
            token.ThrowIfCancellationRequested();
            using var source = factory();
            token.ThrowIfCancellationRequested();
            input = false;
            var root = Directory.CreateDirectory(folder()).FullName;
            var stem = "录音_" + clock().ToString("yyyy-MM-dd_HH-mm-ss", CultureInfo.InvariantCulture);
            M4a? sink = null;
            token.ThrowIfCancellationRequested();
            input = true;
            source.Start();
            try
            {
                var timer = Stopwatch.StartNew();
                Publish("recording", 0, 0);
                long last = 0;
                var samples = new short[Rate / 5];
                int peak = 0;
                try
                {
                    while (!token.IsCancellationRequested && count < MaxFrames && timer.ElapsedMilliseconds < 21600000)
                    {
                        int n = transition && control.WaitOne(0) ? ControlSignal : source.Read(samples, token, control);
                        if (n == ControlSignal)
                        {
                            // Pause at a packet boundary. Discard queued input before
                            // restarting the same client; keep the encoder timeline intact.
                            timer.Stop();
                            source.Pause();
                            peak = 0;
                            Publish("paused", count, 0);
                            if (WaitHandle.WaitAny([token.WaitHandle, control]) == 0 || token.IsCancellationRequested) break;
                            source.Start();
                            timer.Start();
                            Publish("recording", count, 0);
                            continue;
                        }
                        if (n <= 0) break;
                        if (n > samples.Length) throw new InvalidDataException();
                        n = (int)Math.Min(n, MaxFrames - count);
                        input = false;
                        sink ??= new M4a(root);
                        sink.Write(samples, n, count);
                        count += n;
                        if (visible)
                        {
                            for (int i = 0; i < n; i++) peak = Math.Max(peak, Math.Abs((int)samples[i]));
                            long now = timer.ElapsedMilliseconds;
                            if (now - last >= 100)
                            {
                                Publish("recording", count, peak / 32768d);
                                peak = 0;
                                last = now;
                            }
                        }
                        input = true;
                    }
                }
                catch (Exception) when (input && count > 0) { failure = "no-device"; }
                finally { source.End(); }
                input = false;
                if (count > 0)
                {
                    Publish("saving", count, 0);
                    name = sink!.Finish(root, stem);
                }
                else if (!token.IsCancellationRequested) failure = "no-device";
            }
            finally { sink?.Dispose(); }
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception e)
        {
            failure = !input ? "io" : (uint)e.HResult switch {
                0x80070005 => "denied",
                0x8889000A => "busy",
                _ => "no-device"
            };
        }
        Publish(name != null ? "saved" : failure != null ? "error" : "idle", count, 0, name, failure);
    }

    internal const int ControlSignal = -1;
    internal interface ISource : IDisposable
    {
        void Start();
        void Pause();
        int Read(short[] samples, CancellationToken token, WaitHandle control);
        void End();
    }

    // Raw COM interfaces are confined to the MTA worker. Slots include IUnknown.
    static T Method<T>(nint obj, int index) where T : Delegate =>
        Marshal.GetDelegateForFunctionPointer<T>(Marshal.ReadIntPtr(Marshal.ReadIntPtr(obj), index * IntPtr.Size));
    static void Check(int hr) { if (hr < 0) Marshal.ThrowExceptionForHR(hr, new IntPtr(-1)); }
    static void Release(ref nint p) { if (p != 0) { Marshal.Release(p); p = 0; } }
    delegate int Call(nint self);
    delegate int Number(nint self, int value);
    delegate int Pointer(nint self, nint value);

    sealed class Microphone : ISource
    {
        [DllImport("ole32.dll")] static extern int CoCreateInstance(in Guid clsid, nint outer, int context, in Guid iid, out nint obj);
        delegate int DefaultEndpoint(nint self, int direction, int role, out nint device);
        delegate int ActivateClient(nint self, in Guid iid, int context, nint options, out nint client);
        delegate int Initialize(nint self, int mode, uint flags, long duration, long period, in Wave format, nint session);
        delegate int GetService(nint self, in Guid iid, out nint service);
        delegate int GetBuffer(nint self, out nint data, out int count, out int flags, nint devicePosition, nint qpcPosition);
        [StructLayout(LayoutKind.Sequential, Pack = 2)]
        struct Wave { public ushort tag, channels; public int rate, bytes; public ushort alignment, bits, extra; }

        nint client, capture;
        readonly AutoResetEvent ready = new(false);
        WaitHandle[]? waits;
        bool started;
        internal Microphone()
        {
            nint enumerator = 0, device = 0;
            try
            {
                Check(CoCreateInstance(new Guid("BCDE0395-E52F-467C-8E3D-C4579291692E"), 0, 1,
                    new Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), out enumerator));
                Check(Method<DefaultEndpoint>(enumerator, 4)(enumerator, 1, 0, out device));
                Check(Method<ActivateClient>(device, 3)(device, new Guid("1CB9AD4C-DBFA-4C32-B178-C2F568A703B2"), 1, 0, out client));
                // Shared capture, event-driven, let the audio engine convert to PCM16 mono.
                var format = new Wave { tag = 1, channels = 1, rate = Rate, bytes = Rate * 2, alignment = 2, bits = 16 };
                Check(Method<Initialize>(client, 3)(client, 0, 0x80040000, 2000000, 0, format, 0));
                Check(Method<Pointer>(client, 13)(client, ready.SafeWaitHandle.DangerousGetHandle()));
                Check(Method<GetService>(client, 14)(client, new Guid("C8ADBD64-E71E-48A0-A4DE-185C395CD317"), out capture));
            }
            catch { Dispose(); throw; }
            finally { Release(ref device); Release(ref enumerator); }
        }
        public void Start() { Check(Method<Call>(client, 10)(client)); started = true; }
        public void Pause()
        {
            Check(Method<Call>(client, 11)(client)); // IAudioClient::Stop
            started = false;
            Check(Method<Call>(client, 12)(client)); // Reset after ReleaseBuffer
        }
        public int Read(short[] samples, CancellationToken token, WaitHandle control)
        {
            waits ??= [token.WaitHandle, control, ready];
            while (!token.IsCancellationRequested)
            {
                int hr = Method<GetBuffer>(capture, 3)(capture, out var data, out int count, out int flags, 0, 0);
                Check(hr);
                if (hr == 0x08890001) // AUDCLNT_S_BUFFER_EMPTY: wait for the next engine notification.
                {
                    int signal = WaitHandle.WaitAny(waits, 5000);
                    if (signal == WaitHandle.WaitTimeout) throw new TimeoutException();
                    if (signal == 1) return ControlSignal;
                    continue;
                }
                try
                {
                    if (count <= 0 || count > samples.Length) throw new InvalidDataException();
                    if ((flags & 2) != 0) Array.Clear(samples, 0, count);
                    else Marshal.Copy(data, samples, 0, count);
                }
                finally { Check(Method<Number>(capture, 4)(capture, count)); }
                return count;
            }
            return 0;
        }
        public void End()
        {
            if (started) { Method<Call>(client, 11)(client); started = false; }
        }
        public void Dispose()
        {
            End();
            Release(ref capture);
            Release(ref client);
            ready.Dispose();
        }
    }

    sealed class M4a : IDisposable
    {
        [DllImport("mfplat.dll")] static extern int MFStartup(int version, int flags);
        [DllImport("mfplat.dll")] static extern int MFShutdown();
        [DllImport("mfplat.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        static extern int MFCreateFile(int access, int mode, int flags, string path, out nint stream);
        [DllImport("mfreadwrite.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        static extern int MFCreateSinkWriterFromURL(string name, nint stream, nint attributes, out nint sink);
        [DllImport("mfplat.dll")] static extern int MFCreateMediaType(out nint type);
        [DllImport("mfplat.dll")] static extern int MFCreateMemoryBuffer(int size, out nint buffer);
        [DllImport("mfplat.dll")] static extern int MFCreateSample(out nint sample);
        delegate int SetGuid(nint self, in Guid key, in Guid value);
        delegate int SetNumber(nint self, in Guid key, int value);
        delegate int AddStream(nint self, nint mediaType, out int index);
        delegate int InputType(nint self, int index, nint mediaType, nint options);
        delegate int WriteSample(nint self, int index, nint sample);
        delegate int LockBuffer(nint self, out nint data, nint max, nint current);
        delegate int Timestamp(nint self, long time);
        nint file, writer;
        int index;
        bool started;
        readonly string temp;

        internal M4a(string directory)
        {
            temp = Path.Combine(directory, $".magic-{Guid.NewGuid():N}.partial");
            Check(MFStartup(0x20070, 0));
            started = true;
            try { Open(); }
            catch { Dispose(); throw; }
        }

        void Open()
        {
            nint input = 0, output = 0;
            try
            {
                // MF_OPENMODE_FAIL_IF_EXIST. A failed encode is never published as a playable file.
                Check(MFCreateFile(3, 1, 0, temp, out file));
                Check(MFCreateSinkWriterFromURL("recording.m4a", file, 0, out writer));
                Check(MFCreateMediaType(out output));
                Configure(output, true);
                Check(Method<AddStream>(writer, 3)(writer, output, out index));
                Check(MFCreateMediaType(out input));
                Configure(input, false);
                Check(Method<InputType>(writer, 4)(writer, index, input, 0));
                Check(Method<Call>(writer, 5)(writer));
            }
            finally { Release(ref input); Release(ref output); }
        }

        static void Configure(nint type, bool aac)
        {
            // IMFAttributes::SetGUID / SetUINT32, keys from mfapi.h.
            var guid = Method<SetGuid>(type, 24);
            var number = Method<SetNumber>(type, 21);
            Check(guid(type, new Guid("48eba18e-f8c9-4687-bf11-0a74c9f96a8f"), new Guid("73647561-0000-0010-8000-00aa00389b71")));
            Check(guid(type, new Guid("f7e34c9a-42e8-4714-b74b-cb29d72c35e5"),
                new Guid(aac ? "00001610-0000-0010-8000-00aa00389b71" : "00000001-0000-0010-8000-00aa00389b71")));
            Check(number(type, new Guid("37e48bf5-645e-4c5b-89de-ada9e29b696a"), 1)); // channels
            Check(number(type, new Guid("5faeeae7-0290-4c31-9e8a-c534f68d9dba"), Rate));
            Check(number(type, new Guid("f2deb57f-40fa-4764-aa33-ed4f2d1ff669"), 16));
            Check(number(type, new Guid("1aab75c8-cfef-451c-ab95-ac034b8e1731"), aac ? 16000 : Rate * 2));
            if (!aac) Check(number(type, new Guid("322de230-9eeb-43bd-ab7a-ff412251541d"), 2));
        }

        internal void Write(short[] pcm, int count, long offset)
        {
            int bytes = count * 2;
            nint buffer = 0, sample = 0;
            try
            {
                Check(MFCreateMemoryBuffer(bytes, out buffer));
                Check(Method<LockBuffer>(buffer, 3)(buffer, out var data, 0, 0));
                try { Marshal.Copy(pcm, 0, data, count); }
                finally { Check(Method<Call>(buffer, 4)(buffer)); }
                Check(Method<Number>(buffer, 6)(buffer, bytes));
                Check(MFCreateSample(out sample));
                Check(Method<Pointer>(sample, 42)(sample, buffer)); // IMFSample::AddBuffer
                long start = offset * TimeSpan.TicksPerSecond / Rate;
                Check(Method<Timestamp>(sample, 36)(sample, start));
                Check(Method<Timestamp>(sample, 38)(sample, (offset + count) * TimeSpan.TicksPerSecond / Rate - start));
                Check(Method<WriteSample>(writer, 6)(writer, index, sample));
            }
            finally { Release(ref sample); Release(ref buffer); }
        }

        internal string Finish(string directory, string stem)
        {
            Check(Method<Call>(writer, 11)(writer)); // IMFSinkWriter::Finalize
            Close();
            for (int i = 1; i <= 9999; i++)
            {
                string name = (i == 1 ? stem : stem + "_" + i.ToString(CultureInfo.InvariantCulture)) + ".m4a";
                string destination = Path.Combine(directory, name);
                try { File.Move(temp, destination, false); return name; }
                catch (IOException) when (File.Exists(destination)) { }
            }
            throw new IOException();
        }

        void Close() { Release(ref writer); Release(ref file); }
        public void Dispose()
        {
            Close();
            if (started) { MFShutdown(); started = false; }
        }
    }
}
