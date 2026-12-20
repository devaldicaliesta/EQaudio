#pragma once

#include "biquad.h"
#include "config.h"
#include "fft.h"

#include <complex>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace eqa {

inline constexpr unsigned kMaxChannels = 32;
inline constexpr std::size_t kBlock = 256;

std::vector<double> minimumPhaseKernel(const GraphicSpec& spec, double sampleRate);
double graphicGainDb(const GraphicSpec& spec, double frequency);

class Convolver {
public:
    explicit Convolver(const std::vector<double>& kernel);
    void process(double* samples, std::size_t frames);

private:
    void finishBlock();

    std::vector<double> head_;
    std::vector<double> history_;
    std::vector<double> pending_;
    std::vector<double> previous_;
    std::vector<double> tail_;
    std::size_t partitions_ = 0;
    std::size_t slot_ = 0;
    std::size_t fill_ = 0;
    Fft fft_;
    std::vector<std::vector<std::complex<double>>> spectra_;
    std::vector<std::vector<std::complex<double>>> inputs_;
    std::vector<std::complex<double>> work_;
};

class Limiter {
public:
    Limiter(double sampleRate, unsigned channels);
    void process(double* const* planes, std::size_t frames);
    std::size_t latency() const { return lookahead_; }
    double gain() const { return lowest_; }
    void resetMeter() { lowest_ = 1.0; }

private:
    unsigned channels_;
    std::size_t lookahead_;
    double release_;
    double held_ = 1.0;
    double sum_;
    double lowest_ = 1.0;
    std::uint64_t clock_ = 0;
    std::size_t position_ = 0;
    std::size_t head_ = 0;
    std::size_t count_ = 0;
    std::vector<double> delay_;
    std::vector<double> gains_;
    std::vector<double> peaks_;
    std::vector<std::uint64_t> times_;
};

class Chain {
public:
    Chain(const Config& config, double sampleRate, unsigned channels);

    void process(const float* input, float* output, std::size_t frames);
    std::size_t latency() const { return limiter_ ? limiter_->latency() : 0; }
    double limiterGain() const { return limiter_ ? limiter_->gain() : 1.0; }
    void resetMeter() {
        if (limiter_) limiter_->resetMeter();
    }

    std::uint64_t id = 0;

private:
    struct Section {
        Coefficients c;
        double z1 = 0.0;
        double z2 = 0.0;
    };
    struct DelayLine {
        std::vector<double> buffer;
        std::size_t position = 0;
    };
    struct Channel {
        double gain = 1.0;
        std::vector<Section> sections;
        std::vector<Convolver> convolvers;
        DelayLine delay;
    };

    void processBlock(const float* input, float* output, std::size_t frames);

    unsigned channels_;
    std::vector<Channel> state_;
    std::vector<double> planes_;
    std::vector<double*> pointers_;
    double crossfeed_ = 0.0;
    double crossfeedPole_ = 0.0;
    double crossfeedLeft_ = 0.0;
    double crossfeedRight_ = 0.0;
    std::unique_ptr<Limiter> limiter_;
};

}
