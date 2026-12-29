#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

// Opaque RGB dominant quantization adapted from fast-average-color.
// Upstream source and copyright are recorded in prototypes/toolbar-edge-color/README.md and assets/native-shell/licenses/Fast-Average-Color.txt.
namespace ToolbarColor {

using Pixel = std::uint32_t;
constexpr int Divider = 24;
constexpr int BucketSide = (255 + Divider / 2) / Divider + 1;
constexpr int BucketPlane = BucketSide * BucketSide;
constexpr int BucketCount = BucketPlane * BucketSide;
constexpr int FamilyRadius = Divider;
constexpr int SwitchLeadPercent = 8;
constexpr double TransitionTimeConstantMs = 70.0;

struct Color {
    int red = 0, green = 0, blue = 0;
};

inline Color Read(Pixel value) {
    return {static_cast<int>((value >> 16) & 255), static_cast<int>((value >> 8) & 255),
            static_cast<int>(value & 255)};
}

inline Pixel Pack(Color color) {
    return (static_cast<Pixel>(color.red) << 16) | (static_cast<Pixel>(color.green) << 8) | static_cast<Pixel>(color.blue);
}

inline int ChannelDelta(Color a, Color b) {
    return std::max({std::abs(a.red - b.red), std::abs(a.green - b.green), std::abs(a.blue - b.blue)});
}

inline int DistanceSquared(Color a, Color b) {
    int dr = a.red - b.red, dg = a.green - b.green, db = a.blue - b.blue;
    return dr * dr + dg * dg + db * db;
}

inline int BucketIndex(int red, int green, int blue) {
    return red * BucketPlane + green * BucketSide + blue;
}

inline int Quantize(Color color) {
    auto round = [](int value) { return (value + Divider / 2) / Divider; };
    return BucketIndex(round(color.red), round(color.green), round(color.blue));
}

struct Band {
    Pixel const *pixels;
    int pitch, rows, left, right;

    int Size() const { return (right - left) * rows; }

    template<class Work>
    void Visit(Work work) const {
        for (int y = 0; y < rows; ++y) {
            for (int x = left; x < right; ++x) work(pixels[y * pitch + x] & 0xffffff);
        }
    }
};

struct Totals {
    Color sum{};
    int count = 0;

    void Add(Color color) {
        sum.red += color.red;
        sum.green += color.green;
        sum.blue += color.blue;
        ++count;
    }

    void Merge(Totals const &other) {
        sum.red += other.sum.red;
        sum.green += other.sum.green;
        sum.blue += other.sum.blue;
        count += other.count;
    }

    Color Mean() const {
        auto round = [this](int channel) { return (channel + count / 2) / count; };
        return {round(sum.red), round(sum.green), round(sum.blue)};
    }
};

struct Histogram {
    struct Bucket {
        Totals totals;
        Color mean;
    };

    std::array<Bucket, BucketCount> buckets{};
    std::array<int, BucketCount> occupied;
    int occupiedCount = 0;
    int leader = 0;

    explicit Histogram(Band const &band) {
        band.Visit([&](Pixel pixel) {
            auto color = Read(pixel);
            int key = Quantize(color);
            auto &totals = buckets[key].totals;
            if (!totals.count) occupied[occupiedCount++] = key;
            totals.Add(color);
            // A strict comparison keeps the upstream tie order.
            if (totals.count > buckets[leader].totals.count) leader = key;
        });
    }

    std::span<const int> Keys() const { return {occupied.data(), static_cast<std::size_t>(occupiedCount)}; }

    Pixel Dominant() const {
        auto const &totals = buckets[leader].totals;
        return totals.count ? Pack(totals.Mean()) : 0;
    }

    void PrepareMeans() {
        for (int key : Keys()) buckets[key].mean = buckets[key].totals.Mean();
    }

    Totals Family(int key) const {
        auto center = buckets[key].mean;
        int qr = key / BucketPlane, qg = key / BucketSide % BucketSide, qb = key % BucketSide;
        Totals family;
        // With this radius only immediate neighboring bins can qualify.
        for (int r = std::max(0, qr - 1); r < std::min(BucketSide, qr + 2); ++r) {
            for (int g = std::max(0, qg - 1); g < std::min(BucketSide, qg + 2); ++g) {
                for (int b = std::max(0, qb - 1); b < std::min(BucketSide, qb + 2); ++b) {
                    auto const &neighbor = buckets[BucketIndex(r, g, b)];
                    if (neighbor.totals.count && ChannelDelta(center, neighbor.mean) <= FamilyRadius)
                        family.Merge(neighbor.totals);
                }
            }
        }
        return family;
    }

    Pixel Representative(Band const &band, int seed, Color average) const {
        int bestDistance = std::numeric_limits<int>::max();
        Pixel best = 0;
        band.Visit([&](Pixel pixel) {
            Color color = Read(pixel);
            int distance = DistanceSquared(average, color);
            if (distance < bestDistance &&
                ChannelDelta(buckets[seed].mean, buckets[Quantize(color)].mean) <= FamilyRadius) {
                bestDistance = distance;
                best = pixel;
            }
        });
        return best;
    }
};

struct Sample {
    Pixel upstream = 0;
    Pixel target = 0;
};

class DominantPalette {
    std::optional<Pixel> previous;

public:
    Sample Pick(Band const &band) {
        // Solid title bars are common. A single RGB value is always both the
        // winner and the representative, independent of the previous frame.
        if (band.left < band.right && band.rows > 0) {
            Pixel first = band.pixels[band.left] & 0xffffff;
            bool solid = true;
            for (int y = 0; y < band.rows && solid; ++y) {
                auto row = band.pixels + y * band.pitch;
                solid = std::all_of(row + band.left, row + band.right,
                    [first](Pixel pixel) { return (pixel & 0xffffff) == first; });
            }
            if (solid) {
                previous = first;
                return {first, first};
            }
        }
        Histogram histogram(band);
        if (!histogram.occupiedCount) {
            previous.reset();
            return {};
        }
        histogram.PrepareMeans();

        int winner = histogram.leader;
        Totals leading;
        int retainedSeed = winner;
        Totals retained{};
        Color previousColor = previous ? Read(*previous) : Color{};
        for (int key : histogram.Keys()) {
            auto group = histogram.Family(key);
            if (group.count > leading.count || (group.count == leading.count && key == histogram.leader)) {
                leading = group;
                winner = key;
            }
            if (previous && ChannelDelta(previousColor, histogram.buckets[key].mean) <= FamilyRadius &&
                group.count > retained.count) {
                retained = group;
                retainedSeed = key;
            }
        }
        // Close populations of clearly different colors keep the existing hue.
        // A missing color or a clear lead takes effect on the current sample.
        if (retained.count && (leading.count - retained.count) * 100 <= band.Size() * SwitchLeadPercent &&
            ChannelDelta(leading.Mean(), retained.Mean()) > FamilyRadius) {
            winner = retainedSeed;
            leading = retained;
        }

        auto target = histogram.Representative(band, winner, leading.Mean());
        previous = target;
        return {histogram.Dominant(), target};
    }
};

class ColorTransition {
    std::array<double, 3> start{};
    std::optional<Pixel> target;
    double changedAt = 0;

    static std::array<double, 3> Channels(Pixel pixel) {
        auto color = Read(pixel);
        return {static_cast<double>(color.red), static_cast<double>(color.green), static_cast<double>(color.blue)};
    }

    std::array<double, 3> At(double time) const {
        if (!target) return start;
        auto goal = Channels(*target);
        double remaining = std::exp(-std::max(0.0, time - changedAt) / TransitionTimeConstantMs);
        for (std::size_t channel = 0; channel < goal.size(); ++channel)
            goal[channel] = std::lerp(goal[channel], start[channel], remaining);
        return goal;
    }

public:
    void Update(Pixel color, double time) {
        if (target == color) return;
        // Re-target from the visible value at arrival, even across a long gap.
        start = target ? At(time) : Channels(color);
        target = color;
        changedAt = time;
    }

    Pixel Present(double time) const {
        auto rgb = At(time);
        return Pack({static_cast<int>(std::lround(rgb[0])), static_cast<int>(std::lround(rgb[1])),
                     static_cast<int>(std::lround(rgb[2]))});
    }
};

}
