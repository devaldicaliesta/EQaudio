#include "../engine/engine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <random>
#include <sstream>
#include <string>

using namespace eqa;

namespace {

constexpr double kPi = 3.14159265358979323846;
int failures = 0;
int checks = 0;

void check(bool ok, const std::string& name, const std::string& detail = "") {
    ++checks;
    if (!ok) ++failures;
    std::cout << (ok ? "ok    " : "FAIL  ") << name << (detail.empty() ? "" : "  (" + detail + ")") << "\n";
}

std::string text(double v) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.4f", v);
    return buffer;
}

double amplitude(const std::vector<float>& data, unsigned channels, unsigned channel, double f, double fs, std::size_t from) {
    double re = 0.0, im = 0.0, weight = 0.0;
    const std::size_t frames = data.size() / channels;
    for (std::size_t n = from; n < frames; ++n) {
        const double w = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(n - from) / static_cast<double>(frames - from));
        const double x = data[n * channels + channel] * w;
        const double phase = 2.0 * kPi * f * static_cast<double>(n) / fs;
        re += x * std::cos(phase);
        im += x * std::sin(phase);
        weight += w;
    }
    return 2.0 * std::sqrt(re * re + im * im) / weight;
}

std::vector<float> sine(double f, double fs, unsigned channels, std::size_t frames, double level) {
    std::vector<float> data(frames * channels);
    for (std::size_t n = 0; n < frames; ++n) {
        const double value = level * std::sin(2.0 * kPi * f * static_cast<double>(n) / fs);
        for (unsigned c = 0; c < channels; ++c) data[n * channels + c] = static_cast<float>(value);
    }
    return data;
}

std::vector<float> run(const std::string& config, const std::vector<float>& input, double fs, unsigned channels, std::size_t chunk) {
    Engine engine(fs, channels);
    engine.submit(std::make_unique<Chain>(parseConfig(config), fs, channels));
    std::vector<float> output(input.size());
    const std::size_t frames = input.size() / channels;
    for (std::size_t n = 0; n < frames; n += chunk) {
        const std::size_t count = std::min(chunk, frames - n);
        engine.process(input.data() + n * channels, output.data() + n * channels, count);
    }
    return output;
}

double expectedDb(const Config& config, double f, double fs, unsigned channel) {
    double total = 0.0;
    const std::uint32_t bit = 1u << channel;
    for (const auto& g : config.gains) {
        if (g.channels & bit) total += g.gainDb;
    }
    for (const auto& s : config.filters) {
        if (s.channels & bit) total += responseDb(designFilter(s, fs, config.matched), f, fs);
    }
    for (const auto& g : config.graphics) {
        if (g.channels & bit) total += graphicGainDb(g, f);
    }
    return total;
}

void testParser() {
    const Config c = parseConfig("\xEF\xBB\xBF# note\r\nPreamp: -3.2 dB\r\nFilter 1: ON PK Fc 100 Hz Gain 3.5 dB Q 1.41\r\n"
                                 "Filter 2: OFF PK Fc 100 Hz Gain 3 dB Q 1\nfilter: on lsc fc 60 hz gain +2 db q 0.7\n"
                                 "Filter: ON PK Fc 1000 Hz Gain -6 dB BW Oct 1\nChannel: L\nPreamp: -1 dB\nChannel: all\n"
                                 "GraphicEQ: 20 1; 1000 -2; 20000 3\nCrossfeed: 50 %\nLimiter: ON\nPrecision: Matched\nDelay: 2 ms\n");
    const bool counts = c.filters.size() == 3 && c.gains.size() == 2 && c.graphics.size() == 1 && c.delays.size() == 1;
    check(counts, "parser keeps the enabled lines");
    if (!counts) return;
    check(c.filters[0].type == FilterType::Peaking && std::abs(c.filters[0].q - 1.41) < 1e-9, "parser reads a peaking filter");
    check(c.filters[1].type == FilterType::LowShelf && c.filters[1].gainDb == 2.0, "parser ignores case and plus signs");
    check(std::abs(c.filters[2].q - 1.414213562) < 1e-6, "parser converts bandwidth to Q");
    check(c.gains[0].channels == kAllChannels && c.gains[1].channels == 1u, "parser reads per channel gain");
    check(c.graphics[0].points.size() == 3 && c.crossfeed == 0.5 && c.limiter && c.matched, "parser reads the extras");
}

void testFuzz() {
    std::mt19937 random(7);
    const std::string alphabet = "Filter: ON PKLSCHQFcGain0123456789.-+;eE Hz dB\n\r\t#PreampChannelDelayms";
    const char* fragments[] = {"Filter: ON PK Fc 1e308 Hz Gain 1e308 dB Q 1e-308\n", "Filter: ON LSC Fc 0 Hz Gain 3 dB Q 0\n",
                               "Filter: ON HSC Fc 90000 Hz Gain -40 dB Q 0.05\n", "Filter: ON NO Fc 60 Hz\n",
                               "Filter: ON LPQ Fc 5 Hz Q 100\n", "Delay: 999999 samples\n", "Channel: R 2 99 LFE\n",
                               "Preamp: 900 dB\n", "Crossfeed: 900\nLimiter: ON\nPrecision: Matched\n"};
    bool finite = true;
    for (int i = 0; i < 300; ++i) {
        std::string config;
        if (i % 60 == 0) config = "GraphicEQ: 1 40; 1 -60; 2 nan; 3 inf; 20000 5\n";
        for (int k = 0; k < 12; ++k) {
            if (random() % 2) {
                config += fragments[random() % std::size(fragments)];
            } else {
                for (int j = 0; j < 30; ++j) config += alphabet[random() % alphabet.size()];
            }
        }
        const unsigned channels = 1 + random() % 8;
        const double rates[] = {8000, 44100, 48000, 96000, 192000};
        const double fs = rates[random() % 5];
        Chain chain(parseConfig(config), fs, channels);
        std::vector<float> data(500 * channels);
        for (auto& v : data) v = static_cast<float>(static_cast<int>(random() % 2001) - 1000) / 1000.0f;
        for (int k = 0; k < 3; ++k) chain.process(data.data(), data.data(), 500);
        for (const float v : data) finite = finite && std::isfinite(v);
    }
    check(finite, "300 random configs never crash or output NaN");
}

void testResponse() {
    const char* configs[] = {
        "Preamp: -3.2 dB\nFilter: ON LSC Fc 55 Hz Gain 3 dB Q 0.7\nFilter: ON PK Fc 220 Hz Gain -1.8 dB Q 1\n"
        "Filter: ON PK Fc 2700 Hz Gain 2 dB Q 1.4\nFilter: ON PK Fc 4700 Hz Gain -2.5 dB Q 3.5\nFilter: ON HSC Fc 11500 Hz Gain 2 dB Q 0.7\n",
        "Precision: Matched\nPreamp: -8 dB\nFilter: ON PK Fc 12000 Hz Gain 6 dB Q 0.8\nFilter: ON HSC Fc 9000 Hz Gain -5 dB Q 0.7\nFilter: ON HPQ Fc 40 Hz Q 0.7\n",
        "Preamp: -7 dB\nGraphicEQ: 20 4; 60 2; 200 -3; 1000 0; 3000 5; 8000 -4; 16000 2\n"};
    double worst = 0.0, worstGraphic = 0.0;
    for (int i = 0; i < 3; ++i) {
        const Config config = parseConfig(configs[i]);
        for (const double fs : {44100.0, 48000.0, 96000.0}) {
            for (const double f : {31.0, 55.0, 120.0, 220.0, 700.0, 1000.0, 2700.0, 4700.0, 8000.0, 11500.0, 15000.0, 18000.0}) {
                const auto in = sine(f, fs, 2, static_cast<std::size_t>(fs * 0.6), 0.25);
                const auto out = run(configs[i], in, fs, 2, 441);
                const double db = 20.0 * std::log10(amplitude(out, 2, 0, f, fs, static_cast<std::size_t>(fs * 0.2)) / 0.25);
                const double error = std::abs(db - expectedDb(config, f, fs, 0));
                double& target = i == 2 ? worstGraphic : worst;
                target = std::max(target, error);
            }
        }
    }
    check(worst < 0.01, "filters hit the calculated curve", "worst error " + text(worst) + " dB");
    check(worstGraphic < 0.35, "graphic eq hits the requested curve", "worst error " + text(worstGraphic) + " dB");
}

void testMatched() {
    double classicSum = 0.0, matchedSum = 0.0;
    int cases = 0, better = 0;
    bool neverWorse = true;
    for (const FilterType type : {FilterType::Peaking, FilterType::LowShelf, FilterType::HighShelf, FilterType::LowPass, FilterType::HighPass, FilterType::BandPass}) {
        for (const double f : {60.0, 1000.0, 5000.0, 8000.0, 11000.0, 14000.0}) {
            for (const double gain : {-9.0, -3.0, 3.0, 9.0}) {
                for (const double q : {0.5, 0.7, 1.4, 4.0}) {
                    const FilterSpec spec{type, f, gain, q, kAllChannels};
                    const Coefficients a = designFilter(spec, 48000, false);
                    const Coefficients b = designFilter(spec, 48000, true);
                    double ea = 0.0, eb = 0.0;
                    for (double x = 20.0; x < 20000.0; x *= 1.03) {
                        const double target = std::max(analogResponseDb(spec, x), -60.0);
                        ea = std::max(ea, std::abs(target - std::max(responseDb(a, x, 48000), -60.0)));
                        eb = std::max(eb, std::abs(target - std::max(responseDb(b, x, 48000), -60.0)));
                    }
                    neverWorse = neverWorse && eb <= ea + 0.05 && isStable(b);
                    if (type == FilterType::Peaking || type == FilterType::HighShelf) {
                        classicSum += ea;
                        matchedSum += eb;
                        ++cases;
                        if (eb <= ea) ++better;
                    }
                }
            }
        }
    }
    check(neverWorse, "precise treble is never worse than the classic design");
    check(matchedSum < classicSum * 0.5, "precise treble follows the analog curve",
          "average error classic " + text(classicSum / cases) + " dB, precise " + text(matchedSum / cases) + " dB, equal or better in " + std::to_string(better) + "/" + std::to_string(cases));
    for (const FilterSpec& spec : {FilterSpec{FilterType::HighShelf, 11500, 4, 0.7, kAllChannels}, FilterSpec{FilterType::Peaking, 12000, 6, 0.8, kAllChannels}}) {
        for (const double f : {8000.0, 12000.0, 16000.0, 19000.0}) {
            std::cout << "info  " << (spec.type == FilterType::Peaking ? "bell +6 dB 12 kHz" : "shelf +4 dB 11.5 kHz") << " at " << f
                      << " Hz: analog " << text(analogResponseDb(spec, f)) << " classic "
                      << text(responseDb(designFilter(spec, 48000, false), f, 48000)) << " precise "
                      << text(responseDb(designFilter(spec, 48000, true), f, 48000)) << "\n";
        }
    }
}

void testLimiter() {
    const double fs = 48000;
    std::mt19937 random(3);
    std::vector<float> in(static_cast<std::size_t>(fs) * 2 * 2);
    for (std::size_t n = 0; n < in.size() / 2; ++n) {
        const double burst = (n / 6000) % 2 ? 3.0 : 0.3;
        const double noise = static_cast<double>(random() % 2001) / 1000.0 - 1.0;
        const double t = static_cast<double>(n) / fs;
        in[n * 2] = static_cast<float>(burst * std::sin(2.0 * kPi * 70.0 * t) + noise * 0.2);
        in[n * 2 + 1] = static_cast<float>(burst * std::sin(2.0 * kPi * 900.0 * t));
    }
    const auto out = run("Limiter: ON\n", in, fs, 2, 480);
    float peak = 0.0f;
    for (const float v : out) peak = std::max(peak, std::abs(v));
    check(peak <= 0.98856f, "limiter keeps +10 dB overs under the ceiling", "peak " + text(20.0 * std::log10(peak)) + " dBFS");
    const auto quiet = sine(1000, fs, 2, 48000, 0.5);
    const auto same = run("Limiter: ON\n", quiet, fs, 2, 480);
    double error = 0.0;
    const auto latency = static_cast<std::size_t>(fs * 0.0015);
    for (std::size_t n = latency; n < 48000; ++n) {
        error = std::max(error, static_cast<double>(std::abs(same[n * 2] - quiet[(n - latency) * 2])));
    }
    check(error < 1e-7, "limiter leaves quiet audio untouched");
}

void testSwitching() {
    const double fs = 48000;
    Engine engine(fs, 2);
    const std::string a = "Preamp: -6 dB\nFilter: ON LSC Fc 60 Hz Gain 6 dB Q 0.7\n";
    const std::string b = "Preamp: -6 dB\nFilter: ON LSC Fc 60 Hz Gain 5 dB Q 0.7\nFilter: ON PK Fc 3000 Hz Gain -4 dB Q 1\n";
    engine.submit(std::make_unique<Chain>(parseConfig(a), fs, 2));
    const auto in = sine(100, fs, 2, 96000, 0.4);
    std::vector<float> out(in.size());
    int step = 0;
    for (std::size_t n = 0; n < 96000; n += 480) {
        if (++step % 15 == 0) engine.submit(std::make_unique<Chain>(parseConfig(step % 30 ? b : a), fs, 2));
        engine.process(in.data() + n * 2, out.data() + n * 2, 480);
        engine.collect();
    }
    double jump = 0.0;
    for (std::size_t n = 2; n < 96000; ++n) {
        jump = std::max(jump, static_cast<double>(std::abs(out[n * 2] - 2.0f * out[n * 2 - 2] + out[n * 2 - 4])));
    }
    const double natural = 0.4 * std::pow(2.0 * kPi * 100.0 / fs, 2.0);
    check(jump < natural * 3.0, "changing the curve while playing makes no click", "curvature " + text(jump / natural) + "x a clean sine");
}

void testRobustness() {
    const double fs = 48000;
    auto in = sine(1000, fs, 2, 24000, 0.3);
    in[4000] = std::numeric_limits<float>::quiet_NaN();
    in[4003] = std::numeric_limits<float>::infinity();
    const auto out = run("Filter: ON PK Fc 1000 Hz Gain 3 dB Q 1\nGraphicEQ: 20 0; 20000 1\nLimiter: ON\n", in, fs, 2, 480);
    bool finite = true;
    for (const float v : out) finite = finite && std::isfinite(v);
    const double level = 20.0 * std::log10(amplitude(out, 2, 0, 1000, fs, 12000) / 0.3);
    check(finite && std::abs(level - 3.5) < 0.5, "engine recovers after broken input samples", text(level) + " dB");
    const auto clean = sine(440, fs, 2, 24000, 0.7);
    const auto passthrough = run("", clean, fs, 2, 480);
    check(std::memcmp(clean.data(), passthrough.data(), clean.size() * sizeof(float)) == 0, "flat profile is bit exact");
    const auto left = run("Channel: L\nPreamp: -6 dB\nChannel: all\n", clean, fs, 2, 480);
    check(std::abs(left[20002] / clean[20002] - 0.5011872f) < 1e-5f && left[20003] == clean[20003], "left gain only touches the left channel");
    const auto cross = run("Crossfeed: 100\n", clean, fs, 2, 480);
    double error = 0.0;
    for (std::size_t i = 0; i < clean.size(); ++i) error = std::max(error, static_cast<double>(std::abs(cross[i] - clean[i])));
    check(error < 1e-6, "crossfeed leaves centred sound untouched");
    const auto one = run("GraphicEQ: 20 4; 200 -3; 20000 1\n", clean, fs, 2, 1);
    const auto many = run("GraphicEQ: 20 4; 200 -3; 20000 1\n", clean, fs, 2, 997);
    check(one == many, "buffer size does not change the sound");
}

void testSpeed() {
    const double fs = 48000;
    std::string config = "Precision: Matched\nLimiter: ON\nCrossfeed: 50\nGraphicEQ: 20 2; 200 -2; 20000 1\n";
    for (int i = 0; i < 20; ++i) config += "Filter: ON PK Fc " + std::to_string(50 * (i + 1)) + " Hz Gain 2 dB Q 1\n";
    Engine engine(fs, 2);
    engine.submit(std::make_unique<Chain>(parseConfig(config), fs, 2));
    std::vector<float> data = sine(300, fs, 2, 480, 0.3), out(data.size());
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 1000; ++i) engine.process(data.data(), out.data(), 480);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    const double load = seconds / 10.0;
    check(load < 0.5, "20 filters, graphic eq, crossfeed and limiter in real time", text(load * 100.0) + " % of one core");
}

void dumpResponses(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream body;
    body << file.rdbuf();
    const Config config = parseConfig(body.str());
    std::cout << "[";
    bool first = true;
    for (const double fs : {44100.0, 48000.0, 96000.0}) {
        for (double f = 20.0; f < 20000.0; f *= 1.13) {
            char buffer[160];
            std::snprintf(buffer, sizeof buffer, "%s[%.1f,%.9f,%.6f,%.6f]", first ? "" : ",", fs, f, expectedDb(config, f, fs, 0), expectedDb(config, f, fs, 1));
            std::cout << buffer;
            first = false;
        }
    }
    std::cout << "]\n";
}

void dumpTones(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream body;
    body << file.rdbuf();
    const Config config = parseConfig(body.str());
    const char* separator = "{";
    for (const double f : {41.0, 67.0, 127.0, 233.0, 503.0, 1009.0, 2003.0, 2903.0, 4703.0, 7901.0, 11503.0, 15013.0}) {
        std::cout << separator << "\"" << static_cast<int>(f) << "\":" << text(expectedDb(config, f, 48000, 0));
        separator = ",";
    }
    std::cout << "}\n";
}

}

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--tones") {
        dumpTones(argv[2]);
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "--dump") {
        dumpResponses(argv[2]);
        return 0;
    }
    testParser();
    testFuzz();
    testResponse();
    testMatched();
    testLimiter();
    testSwitching();
    testRobustness();
    testSpeed();
    std::cout << checks - failures << "/" << checks << " checks passed\n";
    return failures == 0 ? 0 : 1;
}
