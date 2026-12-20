#include "chain.h"

#include <algorithm>
#include <cmath>

namespace eqa {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kCeiling = 0.9885530946569389;
constexpr double kLogFloor = -400.0;

std::size_t kernelLength(double sampleRate) {
    std::size_t length = 1024;
    while (static_cast<double>(length) < sampleRate * 0.08 && length < 32768) length <<= 1;
    return length;
}

}

double graphicGainDb(const GraphicSpec& spec, double frequency) {
    const auto& points = spec.points;
    if (points.empty()) return 0.0;
    if (frequency <= points.front().frequency) return points.front().gainDb;
    if (frequency >= points.back().frequency) return points.back().gainDb;
    const auto upper = std::lower_bound(points.begin(), points.end(), frequency,
                                        [](const GraphicPoint& p, double f) { return p.frequency < f; });
    const auto lower = upper - 1;
    const double span = std::log(upper->frequency / lower->frequency);
    if (span <= 0.0) return upper->gainDb;
    const double t = std::log(frequency / lower->frequency) / span;
    return lower->gainDb + t * (upper->gainDb - lower->gainDb);
}

std::vector<double> minimumPhaseKernel(const GraphicSpec& spec, double sampleRate) {
    const std::size_t length = kernelLength(sampleRate);
    const std::size_t size = length * 4;
    const Fft fft(size);
    std::vector<std::complex<double>> data(size);
    for (std::size_t i = 0; i <= size / 2; ++i) {
        const double f = std::max(static_cast<double>(i) * sampleRate / static_cast<double>(size), 1.0);
        const double value = std::max(graphicGainDb(spec, f), kLogFloor) * std::log(10.0) / 20.0;
        data[i] = value;
        if (i > 0 && i < size / 2) data[size - i] = value;
    }
    fft.inverse(data.data());
    for (std::size_t i = 1; i < size / 2; ++i) data[i] = data[i].real() * 2.0;
    data[0] = data[0].real();
    data[size / 2] = data[size / 2].real();
    for (std::size_t i = size / 2 + 1; i < size; ++i) data[i] = 0.0;
    fft.forward(data.data());
    for (auto& value : data) value = std::exp(value);
    fft.inverse(data.data());
    std::vector<double> kernel(length);
    const std::size_t fade = length / 4;
    for (std::size_t i = 0; i < length; ++i) {
        double window = 1.0;
        if (i >= length - fade) {
            const double t = static_cast<double>(i - (length - fade)) / static_cast<double>(fade);
            window = 0.5 + 0.5 * std::cos(kPi * t);
        }
        kernel[i] = data[i].real() * window;
    }
    return kernel;
}

Convolver::Convolver(const std::vector<double>& kernel)
    : head_(kBlock, 0.0), history_(kBlock * 2, 0.0), pending_(kBlock, 0.0), previous_(kBlock, 0.0), tail_(kBlock, 0.0),
      fft_(kBlock * 2), work_(kBlock * 2) {
    for (std::size_t i = 0; i < std::min(kBlock, kernel.size()); ++i) head_[kBlock - 1 - i] = kernel[i];
    if (kernel.size() > kBlock) {
        partitions_ = (kernel.size() - 1) / kBlock;
        spectra_.assign(partitions_, std::vector<std::complex<double>>(kBlock * 2));
        inputs_.assign(partitions_, std::vector<std::complex<double>>(kBlock * 2));
        for (std::size_t p = 0; p < partitions_; ++p) {
            const std::size_t offset = (p + 1) * kBlock;
            for (std::size_t i = 0; i < kBlock && offset + i < kernel.size(); ++i) spectra_[p][i] = kernel[offset + i];
            fft_.forward(spectra_[p].data());
        }
    }
}

void Convolver::finishBlock() {
    fill_ = 0;
    if (partitions_ == 0) return;
    slot_ = (slot_ + partitions_ - 1) % partitions_;
    auto& spectrum = inputs_[slot_];
    for (std::size_t i = 0; i < kBlock; ++i) {
        spectrum[i] = previous_[i];
        spectrum[i + kBlock] = pending_[i];
        previous_[i] = pending_[i];
    }
    fft_.forward(spectrum.data());
    std::fill(work_.begin(), work_.end(), std::complex<double>());
    for (std::size_t p = 0; p < partitions_; ++p) {
        const std::complex<double>* x = inputs_[(slot_ + p) % partitions_].data();
        const std::complex<double>* h = spectra_[p].data();
        for (std::size_t i = 0; i < kBlock * 2; ++i) {
            work_[i] += std::complex<double>(x[i].real() * h[i].real() - x[i].imag() * h[i].imag(),
                                             x[i].real() * h[i].imag() + x[i].imag() * h[i].real());
        }
    }
    fft_.inverse(work_.data());
    for (std::size_t i = 0; i < kBlock; ++i) tail_[i] = work_[i + kBlock].real();
}

void Convolver::process(double* samples, std::size_t frames) {
    for (std::size_t n = 0; n < frames; ++n) {
        const double x = samples[n];
        pending_[fill_] = x;
        history_[fill_] = x;
        history_[fill_ + kBlock] = x;
        const double* window = history_.data() + fill_ + 1;
        double sum = 0.0;
        for (std::size_t k = 0; k < kBlock; ++k) sum += head_[k] * window[k];
        samples[n] = sum + tail_[fill_];
        if (++fill_ == kBlock) finishBlock();
    }
}

Limiter::Limiter(double sampleRate, unsigned channels)
    : channels_(channels), lookahead_(std::max<std::size_t>(static_cast<std::size_t>(sampleRate * 0.0015), 16)),
      release_(1.0 - std::exp(-1.0 / (sampleRate * 0.08))), sum_(static_cast<double>(lookahead_)),
      delay_(lookahead_ * channels, 0.0), gains_(lookahead_, 1.0), peaks_(lookahead_ + 2, 0.0),
      times_(lookahead_ + 2, 0) {}

void Limiter::process(double* const* planes, std::size_t frames) {
    const std::size_t capacity = peaks_.size();
    for (std::size_t n = 0; n < frames; ++n) {
        double peak = 0.0;
        for (unsigned c = 0; c < channels_; ++c) peak = std::max(peak, std::abs(planes[c][n]));
        while (count_ > 0 && times_[head_] + lookahead_ < clock_) {
            head_ = (head_ + 1) % capacity;
            --count_;
        }
        while (count_ > 0 && peaks_[(head_ + count_ - 1) % capacity] <= peak) --count_;
        const std::size_t tail = (head_ + count_) % capacity;
        peaks_[tail] = peak;
        times_[tail] = clock_;
        ++count_;
        ++clock_;
        const double highest = peaks_[head_];
        const double target = highest > kCeiling ? kCeiling / highest : 1.0;
        held_ = target < held_ ? target : held_ + (target - held_) * release_;
        if (held_ > 0.9999999) held_ = 1.0;
        sum_ += held_ - gains_[position_];
        gains_[position_] = held_;
        const double gain = std::min(sum_ / static_cast<double>(lookahead_), 1.0);
        lowest_ = std::min(lowest_, gain);
        for (unsigned c = 0; c < channels_; ++c) {
            double& slot = delay_[position_ * channels_ + c];
            const double delayed = slot;
            slot = planes[c][n];
            planes[c][n] = std::clamp(delayed * gain, -kCeiling, kCeiling);
        }
        if (++position_ == lookahead_) {
            position_ = 0;
            sum_ = 0.0;
            for (const double value : gains_) sum_ += value;
        }
    }
}

Chain::Chain(const Config& config, double sampleRate, unsigned channels)
    : channels_(std::clamp(channels, 1u, kMaxChannels)), state_(channels_), planes_(channels_ * kBlock, 0.0),
      pointers_(channels_) {
    std::vector<std::vector<double>> kernels;
    for (const auto& graphic : config.graphics) kernels.push_back(minimumPhaseKernel(graphic, sampleRate));
    for (unsigned c = 0; c < channels_; ++c) {
        pointers_[c] = planes_.data() + c * kBlock;
        Channel& channel = state_[c];
        const std::uint32_t bit = 1u << c;
        double gainDb = 0.0;
        for (const auto& gain : config.gains) {
            if (gain.channels & bit) gainDb += gain.gainDb;
        }
        channel.gain = std::pow(10.0, std::clamp(gainDb, -120.0, 40.0) / 20.0);
        for (const auto& filter : config.filters) {
            if (filter.channels & bit) channel.sections.push_back({designFilter(filter, sampleRate, config.matched)});
        }
        for (std::size_t g = 0; g < kernels.size(); ++g) {
            if (config.graphics[g].channels & bit) channel.convolvers.emplace_back(kernels[g]);
        }
        double delay = 0.0;
        for (const auto& item : config.delays) {
            if (item.channels & bit) delay += item.inSamples ? item.amount : item.amount * sampleRate / 1000.0;
        }
        const auto samples = static_cast<std::size_t>(std::lround(std::min(delay, sampleRate * 2.0)));
        channel.delay.buffer.assign(samples, 0.0);
    }
    if (channels_ >= 2 && config.crossfeed > 0.0) {
        crossfeed_ = 0.4 * config.crossfeed;
        crossfeedPole_ = 1.0 - std::exp(-2.0 * kPi * 700.0 / sampleRate);
    }
    if (config.limiter) limiter_ = std::make_unique<Limiter>(sampleRate, channels_);
}

void Chain::processBlock(const float* input, float* output, std::size_t frames) {
    for (unsigned c = 0; c < channels_; ++c) {
        Channel& channel = state_[c];
        double* plane = pointers_[c];
        for (std::size_t n = 0; n < frames; ++n) {
            const double sample = input[n * channels_ + c];
            plane[n] = std::isfinite(sample) ? std::clamp(sample, -64.0, 64.0) * channel.gain : 0.0;
        }
        for (Section& section : channel.sections) {
            const Coefficients k = section.c;
            double z1 = section.z1;
            double z2 = section.z2;
            for (std::size_t n = 0; n < frames; ++n) {
                const double x = plane[n];
                const double y = k.b0 * x + z1;
                z1 = k.b1 * x - k.a1 * y + z2;
                z2 = k.b2 * x - k.a2 * y;
                plane[n] = y;
            }
            section.z1 = z1;
            section.z2 = z2;
        }
        for (Convolver& convolver : channel.convolvers) convolver.process(plane, frames);
    }
    if (crossfeed_ > 0.0) {
        double* left = pointers_[0];
        double* right = pointers_[1];
        for (std::size_t n = 0; n < frames; ++n) {
            crossfeedLeft_ += crossfeedPole_ * (left[n] - crossfeedLeft_);
            crossfeedRight_ += crossfeedPole_ * (right[n] - crossfeedRight_);
            const double exchange = crossfeed_ * (crossfeedRight_ - crossfeedLeft_);
            left[n] += exchange;
            right[n] -= exchange;
        }
    }
    for (unsigned c = 0; c < channels_; ++c) {
        DelayLine& delay = state_[c].delay;
        if (delay.buffer.empty()) continue;
        double* plane = pointers_[c];
        for (std::size_t n = 0; n < frames; ++n) {
            std::swap(plane[n], delay.buffer[delay.position]);
            if (++delay.position == delay.buffer.size()) delay.position = 0;
        }
    }
    if (limiter_) limiter_->process(pointers_.data(), frames);
    for (unsigned c = 0; c < channels_; ++c) {
        const double* plane = pointers_[c];
        for (std::size_t n = 0; n < frames; ++n) output[n * channels_ + c] = static_cast<float>(plane[n]);
    }
}

void Chain::process(const float* input, float* output, std::size_t frames) {
    while (frames > 0) {
        const std::size_t count = std::min(frames, kBlock);
        processBlock(input, output, count);
        input += count * channels_;
        output += count * channels_;
        frames -= count;
    }
}

}
