package lab.magiccalendar;

/** Android-free policy shared by the service and deterministic lifecycle checks. */
final class ReceiveLifecycle {
    private ReceiveLifecycle() {}

    static boolean automaticAllowed(String binding, String paused, boolean known,
                                    boolean requested, String remembered) {
        if (binding == null || binding.isEmpty() || binding.equals(paused)) return false;
        return !known || requested || !binding.equals(remembered);
    }

    static boolean canRestore(boolean requested, String remembered, String paused) {
        return requested && remembered != null && !remembered.isEmpty() && !remembered.equals(paused);
    }

    static boolean initialLoadPending(boolean busy, boolean paired) { return busy && !paired; }

    static boolean revoked(int status, String code) {
        return status == 401 || status == 403 && ("unauthorized".equals(code)
            || "authorization_revoked".equals(code) || "pairing_revoked".equals(code));
    }

    static final class Retry {
        private int delay = 1000;
        private long networkVersion, lastNetworkSignal = -1;
        synchronized void connected() { delay = 1000; }
        synchronized int failureDelay() { int next = delay; delay = Math.min(30000, delay * 2); return next; }
        synchronized long version() { return networkVersion; }
        synchronized boolean networkChanged(long now) {
            if (lastNetworkSignal >= 0 && now - lastNetworkSignal < 500) return false;
            wake(now);
            return true;
        }
        synchronized void wake(long now) {
            lastNetworkSignal = now;
            delay = 1000;
            networkVersion++;
        }
    }
}
