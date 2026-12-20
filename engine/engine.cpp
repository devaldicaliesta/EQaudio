#include "engine.h"

#include <algorithm>
#include <cstring>

namespace eqa {

Engine::Engine(double sampleRate, unsigned channels)
    : sampleRate_(sampleRate), channels_(std::clamp(channels, 1u, kMaxChannels)),
      warmup_(static_cast<std::size_t>(sampleRate * 0.03)), fade_(static_cast<std::size_t>(sampleRate * 0.02)),
      dry_(kBlock * channels_), wet_(kBlock * channels_) {}

Engine::~Engine() {
    delete current_;
    delete next_;
    delete incoming_.load();
    delete retired_.load();
}

void Engine::submit(std::unique_ptr<Chain> chain) {
    delete incoming_.exchange(chain.release(), std::memory_order_acq_rel);
    collect();
}

void Engine::collect() {
    delete retired_.exchange(nullptr, std::memory_order_acq_rel);
}

double Engine::takeLimiterGain() {
    if (current_ == nullptr) return 1.0;
    const double gain = current_->limiterGain();
    current_->resetMeter();
    return gain;
}

void Engine::processBlock(const float* input, float* output, std::size_t frames) {
    const std::size_t samples = frames * channels_;
    if (next_ == nullptr && retired_.load(std::memory_order_acquire) == nullptr) {
        Chain* incoming = incoming_.exchange(nullptr, std::memory_order_acq_rel);
        if (incoming != nullptr) {
            activeId_.store(incoming->id, std::memory_order_relaxed);
            if (current_ == nullptr) {
                current_ = incoming;
            } else {
                next_ = incoming;
                progress_ = 0;
            }
        }
    }
    if (current_ == nullptr) {
        if (output != input) std::memmove(output, input, samples * sizeof(float));
        return;
    }
    if (next_ == nullptr) {
        current_->process(input, output, frames);
        return;
    }
    std::memcpy(dry_.data(), input, samples * sizeof(float));
    next_->process(dry_.data(), wet_.data(), frames);
    current_->process(dry_.data(), output, frames);
    for (std::size_t n = 0; n < frames; ++n) {
        const std::size_t position = progress_ + n;
        if (position < warmup_) continue;
        const float mix = std::min(static_cast<float>(position - warmup_ + 1) / static_cast<float>(fade_), 1.0f);
        for (unsigned c = 0; c < channels_; ++c) {
            float& sample = output[n * channels_ + c];
            sample += (wet_[n * channels_ + c] - sample) * mix;
        }
    }
    progress_ += frames;
    if (progress_ >= warmup_ + fade_) {
        retired_.store(current_, std::memory_order_release);
        current_ = next_;
        next_ = nullptr;
    }
}

void Engine::process(const float* input, float* output, std::size_t frames) {
    while (frames > 0) {
        const std::size_t count = std::min(frames, kBlock);
        processBlock(input, output, count);
        input += count * channels_;
        output += count * channels_;
        frames -= count;
    }
}

}
