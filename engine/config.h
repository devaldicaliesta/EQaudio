#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace eqa {

enum class FilterType : std::uint8_t {
    Peaking,
    LowShelf,
    HighShelf,
    LowPass,
    HighPass,
    BandPass,
    Notch,
    AllPass
};

inline constexpr std::uint32_t kAllChannels = 0xFFFFFFFFu;
inline constexpr std::size_t kMaxFilters = 128;
inline constexpr std::size_t kMaxGraphics = 4;
inline constexpr std::size_t kMaxGraphicPoints = 512;

struct FilterSpec {
    FilterType type = FilterType::Peaking;
    double frequency = 1000.0;
    double gainDb = 0.0;
    double q = 0.7071067811865476;
    std::uint32_t channels = kAllChannels;
};

struct GraphicPoint {
    double frequency = 0.0;
    double gainDb = 0.0;
};

struct GraphicSpec {
    std::vector<GraphicPoint> points;
    std::uint32_t channels = kAllChannels;
};

struct GainSpec {
    double gainDb = 0.0;
    std::uint32_t channels = kAllChannels;
};

struct DelaySpec {
    double amount = 0.0;
    bool inSamples = false;
    std::uint32_t channels = kAllChannels;
};

struct Config {
    std::vector<FilterSpec> filters;
    std::vector<GraphicSpec> graphics;
    std::vector<GainSpec> gains;
    std::vector<DelaySpec> delays;
    double crossfeed = 0.0;
    bool limiter = false;
    bool matched = false;
};

Config parseConfig(std::string_view text);
std::uint64_t hashText(std::string_view text);

}
