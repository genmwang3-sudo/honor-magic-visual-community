#pragma once
#include "system.h"

namespace magic::system
{
class DockProgressProvider
{
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    static constexpr unsigned Topic = 4096;
    explicit DockProgressProvider(std::shared_ptr<ChangeState>);
    ~DockProgressProvider();
    JsonObject Subscribe(bool enabled);
    JsonObject Read() const;
    void Observe(DWORD event, HWND window);
};
}
