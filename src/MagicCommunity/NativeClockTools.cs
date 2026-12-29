using System;
using System.Collections.Generic;
using System.Diagnostics;

namespace MagicCommunity;

// Session-only state. Both tools use the same monotonic Windows elapsed-time
// base; no timer, UTC clock, file, registry, notification or system action is owned.
internal sealed class NativeClockTools
{
    internal const long DefaultCountdownMs = 25 * 60_000;
    internal const long MaximumCountdownMs = (99 * 60 + 59) * 60_000;
    internal const int MaximumLaps = 1000;
    internal sealed record LapValue(int number, long ms);
    internal sealed record State(string view, long countdownMs, bool countdownRunning,
        long stopwatchMs, bool stopwatchRunning, long sampleQpc,
        long frequency, LapValue[] laps, string note);

    private readonly object gate = new();
    private readonly Func<long> qpc;
    private readonly long frequency;
    private string view = "calendar", note = "";
    private long countdownMs = DefaultCountdownMs, countdownStarted, countdownCeiling = DefaultCountdownMs;
    private bool countdownRunning, stopwatchRunning;
    private long stopwatchMs, stopwatchStarted, stopwatchFloor;
    private readonly List<LapValue> laps = new();

    internal NativeClockTools(Func<long>? qpc = null, long? frequency = null)
    {
        this.qpc = qpc ?? Stopwatch.GetTimestamp;
        this.frequency = frequency ?? Stopwatch.Frequency;
        if (this.frequency <= 0) throw new ArgumentOutOfRangeException(nameof(frequency));
    }

    internal void Select(string value)
    {
        if (value is not ("calendar" or "countdown" or "stopwatch"))
            throw new ArgumentException("未知时钟视图。", nameof(value));
        lock (gate) view = value;
    }

    internal void SetCountdown(int hours, int minutes)
    {
        if (hours is < 0 or > 99) throw new ArgumentOutOfRangeException(nameof(hours));
        if (minutes is < 0 or > 59) throw new ArgumentOutOfRangeException(nameof(minutes));
        lock (gate)
        {
            ObserveCountdown(qpc());
            if (countdownRunning) return;
            countdownMs = countdownCeiling = Math.Max(60_000, (hours * 60L + minutes) * 60_000);
            countdownStarted = 0;
            note = "";
        }
    }

    internal void AdjustCountdown(int minutes)
    {
        if (minutes is not (-60 or -5 or -1 or 1 or 5 or 60))
            throw new ArgumentOutOfRangeException(nameof(minutes));
        lock (gate)
        {
            ObserveCountdown(qpc());
            if (countdownRunning) return;
            countdownMs = countdownCeiling = Math.Clamp(countdownMs + minutes * 60_000L, 60_000, MaximumCountdownMs);
            countdownStarted = 0;
            note = "";
        }
    }

    internal void ToggleCountdown()
    {
        lock (gate)
        {
            long sample = qpc();
            ObserveCountdown(sample);
            if (countdownRunning)
            {
                countdownMs = countdownCeiling = CountdownValue(sample);
                countdownRunning = false;
                countdownStarted = 0;
            }
            else
            {
                if (countdownMs == 0) countdownMs = DefaultCountdownMs;
                countdownCeiling = countdownMs;
                countdownStarted = sample;
                countdownRunning = true;
            }
            note = "";
        }
    }

    internal void ResetCountdown()
    {
        lock (gate)
        {
            countdownRunning = false;
            countdownMs = countdownCeiling = DefaultCountdownMs;
            countdownStarted = 0;
            note = "";
        }
    }

    internal void ToggleStopwatch()
    {
        lock (gate)
        {
            long sample = qpc();
            if (stopwatchRunning)
            {
                stopwatchMs = StopwatchValue(sample);
                stopwatchRunning = false;
            }
            else
            {
                stopwatchStarted = sample;
                stopwatchRunning = true;
            }
            note = "";
        }
    }

    internal void ResetStopwatch()
    {
        lock (gate)
        {
            stopwatchRunning = false;
            stopwatchMs = stopwatchStarted = stopwatchFloor = 0;
            laps.Clear();
            note = "";
        }
    }

    internal void Lap()
    {
        lock (gate)
        {
            if (!stopwatchRunning) return;
            if (laps.Count == MaximumLaps) { note = "计次已达 1000 条，请重置后继续计次。"; return; }
            laps.Insert(0, new(laps.Count + 1, StopwatchValue(qpc())));
            note = "";
        }
    }

    internal State Snapshot()
    {
        lock (gate)
        {
            long sample = qpc();
            ObserveCountdown(sample);
            return new(view, countdownRunning ? CountdownValue(sample) : countdownMs,
                countdownRunning, StopwatchValue(sample), stopwatchRunning,
                sample, frequency, laps.ToArray(), note);
        }
    }

    private void ObserveCountdown(long sample)
    {
        if (!countdownRunning || CountdownValue(sample) > 0) return;
        countdownRunning = false;
        countdownMs = countdownStarted = countdownCeiling = 0;
        note = "倒计时已结束";
    }

    private long CountdownValue(long sample)
    {
        long value = Math.Max(0, countdownMs - Elapsed(sample, countdownStarted));
        // A damaged/injected counter cannot increase a running countdown.
        countdownCeiling = Math.Min(countdownCeiling, value);
        return countdownCeiling;
    }

    private long StopwatchValue(long sample)
    {
        long value = stopwatchRunning
            ? Saturate((decimal)stopwatchMs + Elapsed(sample, stopwatchStarted))
            : stopwatchMs;
        // A damaged/injected counter cannot emit negative or decreasing time.
        stopwatchFloor = Math.Max(stopwatchFloor, value);
        return stopwatchFloor;
    }

    private long Elapsed(long sample, long started) =>
        Saturate(Math.Max(0m, (decimal)sample - started) * 1000 / frequency);
    private static long Saturate(decimal value) =>
        (long)Math.Clamp(value, long.MinValue, long.MaxValue);
}
