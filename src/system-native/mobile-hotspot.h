#pragma once
#include "system.h"

namespace magic::system
{
// On-demand Windows Mobile Hotspot. Never reads or rewrites AP credentials.
class MobileHotspotProvider
{
    struct Impl;
    std::unique_ptr<Impl> impl;
  public:
    MobileHotspotProvider();
    ~MobileHotspotProvider();
    JsonObject Read();
    JsonObject Set(JsonObject const &);
};
}
