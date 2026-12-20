#include "config.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>

namespace eqa {
namespace {

bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f';
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && isSpace(s.front())) s.remove_prefix(1);
    while (!s.empty() && isSpace(s.back())) s.remove_suffix(1);
    return s;
}

char lower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool equalsNoCase(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return lower(x) == lower(y); });
}

bool startsWithNoCase(std::string_view a, std::string_view prefix) {
    return a.size() >= prefix.size() && equalsNoCase(a.substr(0, prefix.size()), prefix);
}

std::vector<std::string_view> tokenize(std::string_view s) {
    std::vector<std::string_view> out;
    std::size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && isSpace(s[i])) ++i;
        const std::size_t start = i;
        while (i < s.size() && !isSpace(s[i])) ++i;
        if (i > start) out.push_back(s.substr(start, i - start));
    }
    return out;
}

bool parseNumber(std::string_view s, double& out) {
    if (!s.empty() && s.front() == '+') s.remove_prefix(1);
    if (s.empty() || s.size() > 32) return false;
    double value = 0.0;
    const auto result = std::from_chars(s.data(), s.data() + s.size(), value);
    if (result.ec != std::errc() || result.ptr == s.data() || !std::isfinite(value)) return false;
    out = value;
    return true;
}

bool lookupType(std::string_view name, FilterType& type, double& defaultQ) {
    struct Entry {
        std::string_view name;
        FilterType type;
        double q;
    };
    static constexpr double butterworth = 0.7071067811865476;
    static constexpr Entry entries[] = {
        {"PK", FilterType::Peaking, 1.0},          {"PEQ", FilterType::Peaking, 1.0},
        {"Modal", FilterType::Peaking, 1.0},       {"LSC", FilterType::LowShelf, butterworth},
        {"LS", FilterType::LowShelf, butterworth}, {"HSC", FilterType::HighShelf, butterworth},
        {"HS", FilterType::HighShelf, butterworth}, {"LP", FilterType::LowPass, butterworth},
        {"LPQ", FilterType::LowPass, butterworth}, {"HP", FilterType::HighPass, butterworth},
        {"HPQ", FilterType::HighPass, butterworth}, {"BP", FilterType::BandPass, butterworth},
        {"NO", FilterType::Notch, 30.0},           {"AP", FilterType::AllPass, butterworth}};
    for (const Entry& entry : entries) {
        if (equalsNoCase(entry.name, name)) {
            type = entry.type;
            defaultQ = entry.q;
            return true;
        }
    }
    return false;
}

bool parseFilter(std::string_view value, std::uint32_t channels, FilterSpec& out) {
    const auto tokens = tokenize(value);
    if (tokens.size() < 2 || !equalsNoCase(tokens[0], "ON")) return false;
    FilterSpec spec;
    spec.channels = channels;
    double defaultQ = 1.0;
    if (!lookupType(tokens[1], spec.type, defaultQ)) return false;
    spec.q = defaultQ;
    bool hasFrequency = false;
    for (std::size_t i = 2; i < tokens.size(); ++i) {
        double number = 0.0;
        if (equalsNoCase(tokens[i], "Fc") && i + 1 < tokens.size() && parseNumber(tokens[i + 1], number)) {
            spec.frequency = number;
            hasFrequency = true;
            ++i;
        } else if (equalsNoCase(tokens[i], "Gain") && i + 1 < tokens.size() && parseNumber(tokens[i + 1], number)) {
            spec.gainDb = number;
            ++i;
        } else if (equalsNoCase(tokens[i], "Q") && i + 1 < tokens.size() && parseNumber(tokens[i + 1], number)) {
            spec.q = number;
            ++i;
        } else if (equalsNoCase(tokens[i], "BW") && i + 2 < tokens.size() && equalsNoCase(tokens[i + 1], "Oct") &&
                   parseNumber(tokens[i + 2], number) && number > 0.0) {
            const double power = std::exp2(std::min(number, 10.0));
            spec.q = std::sqrt(power) / (power - 1.0);
            i += 2;
        }
    }
    if (!hasFrequency || !(spec.frequency > 0.0) || !(spec.q > 0.0)) return false;
    spec.frequency = std::clamp(spec.frequency, 5.0, 96000.0);
    spec.gainDb = std::clamp(spec.gainDb, -40.0, 40.0);
    spec.q = std::clamp(spec.q, 0.05, 100.0);
    out = spec;
    return true;
}

std::uint32_t parseChannels(std::string_view value) {
    struct Entry {
        std::string_view name;
        std::uint32_t mask;
    };
    static constexpr Entry entries[] = {{"L", 1u},   {"R", 2u},   {"C", 4u},    {"LFE", 8u},  {"SUB", 8u},
                                        {"RL", 16u}, {"RR", 32u}, {"SL", 64u}, {"SR", 128u}, {"all", kAllChannels}};
    std::uint32_t mask = 0;
    for (const auto token : tokenize(value)) {
        for (const Entry& entry : entries) {
            if (equalsNoCase(entry.name, token)) mask |= entry.mask;
        }
        double number = 0.0;
        if (parseNumber(token, number) && number >= 1.0 && number <= 32.0) {
            mask |= 1u << (static_cast<unsigned>(number) - 1u);
        }
    }
    return mask;
}

bool parseGraphic(std::string_view value, std::uint32_t channels, GraphicSpec& out) {
    GraphicSpec spec;
    spec.channels = channels;
    std::size_t start = 0;
    while (start <= value.size() && spec.points.size() < kMaxGraphicPoints) {
        const std::size_t end = std::min(value.find(';', start), value.size());
        const auto tokens = tokenize(value.substr(start, end - start));
        double frequency = 0.0;
        double gain = 0.0;
        if (tokens.size() >= 2 && parseNumber(tokens[0], frequency) && parseNumber(tokens[1], gain) && frequency > 0.0) {
            spec.points.push_back({std::clamp(frequency, 1.0, 96000.0), std::clamp(gain, -60.0, 40.0)});
        }
        start = end + 1;
    }
    if (spec.points.empty()) return false;
    std::stable_sort(spec.points.begin(), spec.points.end(),
                     [](const GraphicPoint& a, const GraphicPoint& b) { return a.frequency < b.frequency; });
    out = std::move(spec);
    return true;
}

}

Config parseConfig(std::string_view text) {
    Config config;
    if (text.size() >= 3 && text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
    std::uint32_t channels = kAllChannels;
    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t end = std::min(text.find('\n', start), text.size());
        std::string_view line = trim(text.substr(start, end - start));
        start = end + 1;
        if (line.empty() || line.front() == '#') continue;
        const std::size_t colon = line.find(':');
        if (colon == std::string_view::npos) continue;
        const std::string_view key = trim(line.substr(0, colon));
        const std::string_view value = trim(line.substr(colon + 1));
        const auto tokens = tokenize(value);
        double number = 0.0;
        if (startsWithNoCase(key, "Filter")) {
            FilterSpec spec;
            if (channels != 0 && config.filters.size() < kMaxFilters && parseFilter(value, channels, spec)) {
                config.filters.push_back(spec);
            }
        } else if (equalsNoCase(key, "Preamp")) {
            if (channels != 0 && !tokens.empty() && parseNumber(tokens[0], number)) {
                config.gains.push_back({std::clamp(number, -100.0, 30.0), channels});
            }
        } else if (equalsNoCase(key, "Channel")) {
            channels = parseChannels(value);
        } else if (equalsNoCase(key, "Delay")) {
            if (channels != 0 && !tokens.empty() && parseNumber(tokens[0], number) && number > 0.0) {
                const bool samples = tokens.size() > 1 && equalsNoCase(tokens[1], "samples");
                config.delays.push_back({std::min(number, samples ? 96000.0 : 1000.0), samples, channels});
            }
        } else if (equalsNoCase(key, "GraphicEQ")) {
            GraphicSpec spec;
            if (channels != 0 && config.graphics.size() < kMaxGraphics && parseGraphic(value, channels, spec)) {
                config.graphics.push_back(std::move(spec));
            }
        } else if (equalsNoCase(key, "Crossfeed")) {
            if (!tokens.empty() && parseNumber(tokens[0], number)) config.crossfeed = std::clamp(number / 100.0, 0.0, 1.0);
        } else if (equalsNoCase(key, "Limiter")) {
            config.limiter = !tokens.empty() && equalsNoCase(tokens[0], "ON");
        } else if (equalsNoCase(key, "Precision")) {
            config.matched = !tokens.empty() && equalsNoCase(tokens[0], "Matched");
        }
    }
    return config;
}

std::uint64_t hashText(std::string_view text) {
    std::uint64_t hash = 1469598103934665603ull;
    for (const char c : text) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ull;
    }
    return hash;
}

}
