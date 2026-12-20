#pragma once

#include <cmath>
#include <complex>
#include <cstddef>
#include <utility>
#include <vector>

namespace eqa {

class Fft {
public:
    explicit Fft(std::size_t size) : size_(size), twiddles_(size / 2), swaps_() {
        for (std::size_t i = 0; i < size / 2; ++i) {
            const double angle = -2.0 * 3.14159265358979323846 * static_cast<double>(i) / static_cast<double>(size);
            twiddles_[i] = {std::cos(angle), std::sin(angle)};
        }
        for (std::size_t i = 1, j = 0; i < size; ++i) {
            std::size_t bit = size >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) swaps_.emplace_back(i, j);
        }
    }

    std::size_t size() const { return size_; }

    void forward(std::complex<double>* data) const {
        for (const auto& [a, b] : swaps_) std::swap(data[a], data[b]);
        for (std::size_t length = 2; length <= size_; length <<= 1) {
            const std::size_t half = length / 2;
            const std::size_t step = size_ / length;
            for (std::size_t i = 0; i < size_; i += length) {
                for (std::size_t k = 0; k < half; ++k) {
                    const std::complex<double> w = twiddles_[k * step];
                    const std::complex<double> v = data[i + k + half];
                    const std::complex<double> t(v.real() * w.real() - v.imag() * w.imag(),
                                                 v.real() * w.imag() + v.imag() * w.real());
                    const std::complex<double> u = data[i + k];
                    data[i + k] = u + t;
                    data[i + k + half] = u - t;
                }
            }
        }
    }

    void inverse(std::complex<double>* data) const {
        for (std::size_t i = 0; i < size_; ++i) data[i] = std::conj(data[i]);
        forward(data);
        const double scale = 1.0 / static_cast<double>(size_);
        for (std::size_t i = 0; i < size_; ++i) data[i] = std::conj(data[i]) * scale;
    }

private:
    std::size_t size_;
    std::vector<std::complex<double>> twiddles_;
    std::vector<std::pair<std::size_t, std::size_t>> swaps_;
};

}
