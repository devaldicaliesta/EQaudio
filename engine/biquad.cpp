#include "biquad.h"

#include <algorithm>
#include <cmath>

namespace eqa {
namespace {

constexpr double kPi = 3.14159265358979323846;

double analogPower(const FilterSpec& spec, double ratio) {
    const double a = std::pow(10.0, spec.gainDb / 40.0);
    const double x = ratio * ratio;
    const double q2 = spec.q * spec.q;
    const double base = (1.0 - x) * (1.0 - x) + x / q2;
    switch (spec.type) {
    case FilterType::LowPass:
        return 1.0 / base;
    case FilterType::HighPass:
        return x * x / base;
    case FilterType::BandPass:
        return x / q2 / base;
    case FilterType::Notch:
        return (1.0 - x) * (1.0 - x) / base;
    case FilterType::Peaking:
        return ((1.0 - x) * (1.0 - x) + x * a * a / q2) / ((1.0 - x) * (1.0 - x) + x / (a * a * q2));
    case FilterType::LowShelf:
        return a * a * ((a - x) * (a - x) + x * a / q2) / ((1.0 - a * x) * (1.0 - a * x) + x * a / q2);
    case FilterType::HighShelf:
        return a * a * ((1.0 - a * x) * (1.0 - a * x) + x * a / q2) / ((a - x) * (a - x) + x * a / q2);
    case FilterType::AllPass:
        break;
    }
    return 1.0;
}

Coefficients designClassic(const FilterSpec& spec, double sampleRate) {
    const double a = std::pow(10.0, spec.gainDb / 40.0);
    const double w = 2.0 * kPi * spec.frequency / sampleRate;
    const double c = std::cos(w);
    const double alpha = std::sin(w) / (2.0 * spec.q);
    const double beta = 2.0 * std::sqrt(a) * alpha;
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a0 = 1.0, a1 = 0.0, a2 = 0.0;
    switch (spec.type) {
    case FilterType::Peaking:
        b0 = 1.0 + alpha * a;
        b1 = -2.0 * c;
        b2 = 1.0 - alpha * a;
        a0 = 1.0 + alpha / a;
        a1 = -2.0 * c;
        a2 = 1.0 - alpha / a;
        break;
    case FilterType::LowShelf:
        b0 = a * ((a + 1.0) - (a - 1.0) * c + beta);
        b1 = 2.0 * a * ((a - 1.0) - (a + 1.0) * c);
        b2 = a * ((a + 1.0) - (a - 1.0) * c - beta);
        a0 = (a + 1.0) + (a - 1.0) * c + beta;
        a1 = -2.0 * ((a - 1.0) + (a + 1.0) * c);
        a2 = (a + 1.0) + (a - 1.0) * c - beta;
        break;
    case FilterType::HighShelf:
        b0 = a * ((a + 1.0) + (a - 1.0) * c + beta);
        b1 = -2.0 * a * ((a - 1.0) + (a + 1.0) * c);
        b2 = a * ((a + 1.0) + (a - 1.0) * c - beta);
        a0 = (a + 1.0) - (a - 1.0) * c + beta;
        a1 = 2.0 * ((a - 1.0) - (a + 1.0) * c);
        a2 = (a + 1.0) - (a - 1.0) * c - beta;
        break;
    case FilterType::LowPass:
        b0 = (1.0 - c) / 2.0;
        b1 = 1.0 - c;
        b2 = b0;
        a0 = 1.0 + alpha;
        a1 = -2.0 * c;
        a2 = 1.0 - alpha;
        break;
    case FilterType::HighPass:
        b0 = (1.0 + c) / 2.0;
        b1 = -(1.0 + c);
        b2 = b0;
        a0 = 1.0 + alpha;
        a1 = -2.0 * c;
        a2 = 1.0 - alpha;
        break;
    case FilterType::BandPass:
        b0 = alpha;
        b1 = 0.0;
        b2 = -alpha;
        a0 = 1.0 + alpha;
        a1 = -2.0 * c;
        a2 = 1.0 - alpha;
        break;
    case FilterType::Notch:
        b0 = 1.0;
        b1 = -2.0 * c;
        b2 = 1.0;
        a0 = 1.0 + alpha;
        a1 = -2.0 * c;
        a2 = 1.0 - alpha;
        break;
    case FilterType::AllPass:
        b0 = 1.0 - alpha;
        b1 = -2.0 * c;
        b2 = 1.0 + alpha;
        a0 = 1.0 + alpha;
        a1 = -2.0 * c;
        a2 = 1.0 - alpha;
        break;
    }
    return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}

bool finite(const Coefficients& c) {
    return std::isfinite(c.b0) && std::isfinite(c.b1) && std::isfinite(c.b2) && std::isfinite(c.a1) &&
           std::isfinite(c.a2);
}

bool designMatched(const FilterSpec& spec, double sampleRate, Coefficients& out) {
    if (spec.type == FilterType::Notch || spec.type == FilterType::AllPass) return false;
    const bool gainType = spec.type == FilterType::Peaking || spec.type == FilterType::LowShelf ||
                          spec.type == FilterType::HighShelf;
    if (gainType && spec.gainDb < 0.0) {
        FilterSpec inverse = spec;
        inverse.gainDb = -spec.gainDb;
        Coefficients c;
        if (!designMatched(inverse, sampleRate, c) || c.b0 == 0.0) return false;
        out = {1.0 / c.b0, c.a1 / c.b0, c.a2 / c.b0, c.b1 / c.b0, c.b2 / c.b0};
        return finite(out) && isStable(out);
    }
    const double a = std::pow(10.0, spec.gainDb / 40.0);
    const double w0 = 2.0 * kPi * spec.frequency / sampleRate;
    double natural = 1.0;
    double damping = 1.0 / (2.0 * spec.q);
    if (spec.type == FilterType::Peaking) damping /= a;
    if (spec.type == FilterType::LowShelf) natural = 1.0 / std::sqrt(a);
    if (spec.type == FilterType::HighShelf) natural = std::sqrt(a);
    const double wn = std::min(w0 * natural, kPi * 0.98);
    const double decay = std::exp(-damping * wn);
    const double a1 = damping <= 1.0 ? -2.0 * decay * std::cos(std::sqrt(1.0 - damping * damping) * wn)
                                     : -2.0 * decay * std::cosh(std::sqrt(damping * damping - 1.0) * wn);
    const double a2 = decay * decay;
    const double s = std::sin(w0 / 2.0);
    const double phi1 = s * s;
    const double phi0 = 1.0 - phi1;
    const double phi2 = 4.0 * phi0 * phi1;
    const double A0 = (1.0 + a1 + a2) * (1.0 + a1 + a2);
    const double A1 = (1.0 - a1 + a2) * (1.0 - a1 + a2);
    const double A2 = -4.0 * a2;
    const double denominator = A0 * phi0 + A1 * phi1 + A2 * phi2;
    if (spec.type == FilterType::HighPass) {
        const double b0 = spec.q * std::sqrt(std::max(denominator, 0.0)) / (4.0 * phi1);
        out = {b0, -2.0 * b0, b0, a1, a2};
        return finite(out) && isStable(out);
    }
    const double B0 = analogPower(spec, 0.0) * A0;
    const double B1 = analogPower(spec, sampleRate / 2.0 / spec.frequency) * A1;
    const double B2 = (analogPower(spec, 1.0) * denominator - B0 * phi0 - B1 * phi1) / phi2;
    const double r0 = std::sqrt(std::max(B0, 0.0));
    const double r1 = std::sqrt(std::max(B1, 0.0));
    const double W = 0.5 * (r0 + r1);
    const double discriminant = W * W + B2;
    if (discriminant < 0.0) return false;
    const double b0 = 0.5 * (W + std::sqrt(discriminant));
    if (b0 == 0.0) return false;
    out = {b0, 0.5 * (r0 - r1), -B2 / (4.0 * b0), a1, a2};
    return finite(out) && isStable(out);
}

double worstError(const Coefficients& c, const FilterSpec& spec, double sampleRate) {
    const double top = std::min(20000.0, sampleRate * 0.46);
    double worst = 0.0;
    for (int i = 0; i <= 60; ++i) {
        const double f = 20.0 * std::pow(top / 20.0, i / 60.0);
        const double target = std::max(analogResponseDb(spec, f), -60.0);
        const double actual = std::max(responseDb(c, f, sampleRate), -60.0);
        worst = std::max(worst, std::abs(target - actual));
    }
    return worst;
}

}

bool isStable(const Coefficients& c) {
    return std::abs(c.a2) < 1.0 && std::abs(c.a1) < 1.0 + c.a2;
}

double responseDb(const Coefficients& c, double frequency, double sampleRate) {
    const double w = 2.0 * kPi * frequency / sampleRate;
    const double c1 = std::cos(w), s1 = std::sin(w), c2 = std::cos(2.0 * w), s2 = std::sin(2.0 * w);
    const double nr = c.b0 + c.b1 * c1 + c.b2 * c2, ni = c.b1 * s1 + c.b2 * s2;
    const double dr = 1.0 + c.a1 * c1 + c.a2 * c2, di = c.a1 * s1 + c.a2 * s2;
    return 10.0 * std::log10(std::max((nr * nr + ni * ni) / (dr * dr + di * di), 1e-30));
}

double analogResponseDb(const FilterSpec& spec, double frequency) {
    return 10.0 * std::log10(std::max(analogPower(spec, frequency / spec.frequency), 1e-30));
}

Coefficients designFilter(const FilterSpec& input, double sampleRate, bool matched) {
    FilterSpec spec = input;
    spec.frequency = std::clamp(spec.frequency, 1.0, sampleRate * 0.49);
    const Coefficients classic = designClassic(spec, sampleRate);
    const bool classicOk = finite(classic) && isStable(classic);
    if (matched) {
        Coefficients candidate;
        if (designMatched(spec, sampleRate, candidate) &&
            (!classicOk || worstError(candidate, spec, sampleRate) < worstError(classic, spec, sampleRate))) {
            return candidate;
        }
    }
    return classicOk ? classic : Coefficients{};
}

}
