#pragma once

#include "chain.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace eqa {

class Engine {
public:
    Engine(double sampleRate, unsigned channels);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    void submit(std::unique_ptr<Chain> chain);
    void collect();
    void process(const float* input, float* output, std::size_t frames);

    double sampleRate() const { return sampleRate_; }
    unsigned channels() const { return channels_; }
    std::uint64_t activeId() const { return activeId_.load(std::memory_order_relaxed); }
    double takeLimiterGain();

private:
    void processBlock(const float* input, float* output, std::size_t frames);

    double sampleRate_;
    unsigned channels_;
    std::size_t warmup_;
    std::size_t fade_;
    std::size_t progress_ = 0;
    Chain* current_ = nullptr;
    Chain* next_ = nullptr;
    std::atomic<Chain*> incoming_{nullptr};
    std::atomic<Chain*> retired_{nullptr};
    std::atomic<std::uint64_t> activeId_{0};
    std::vector<float> dry_;
    std::vector<float> wet_;
};

}
