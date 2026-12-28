#pragma once
#include <windows.h>
#include <array>
#include <atomic>
#include <mutex>

namespace magic::system {
class VolumeKeyQueue {
  public:
    static constexpr size_t Capacity = 64;
    struct Batch {
        std::array<DWORD, Capacity> keys{};
        size_t count = 0;
    };
    static unsigned Bit(DWORD key) {
        return key >= VK_VOLUME_MUTE && key <= VK_VOLUME_UP ? 1u << (key - VK_VOLUME_MUTE) : 0;
    }
    VolumeKeyQueue() : ready(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~VolumeKeyQueue() { if (ready) CloseHandle(ready); }
    HANDLE ReadyEvent() const { return ready; }
    bool Enabled() const { return enabled.load(); }
    void SetEnabled(bool value) {
        std::scoped_lock lock(gate);
        enabled.store(value);
        if (!value) {
            pending.count = 0;
            if (ready) ResetEvent(ready);
        }
    }
    bool TryPush(DWORD key) {
        if (!Bit(key) || !enabled.load()) return false;
        // The input hook passes the key through if the consumer owns the lock.
        std::unique_lock lock(gate, std::try_to_lock);
        if (!lock.owns_lock() || !enabled.load() || pending.count == Capacity) return false;
        pending.keys[pending.count++] = key;
        SetEvent(ready);
        return true;
    }
    Batch Take() {
        std::scoped_lock lock(gate);
        auto batch = pending;
        pending.count = 0;
        if (ready) ResetEvent(ready);
        return batch;
    }

  private:
    HANDLE ready;
    std::atomic<bool> enabled{false};
    std::mutex gate;
    Batch pending;
};
}
